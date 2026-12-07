// SPDX-License-Identifier: MPL-2.0
#include "nbt/worker/phone_channel.hpp"
#include "nbt/log.h"
#include "nbt/worker/web.hpp"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <utility>
namespace nbt {
namespace worker {
namespace {
bool again() {
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
}
void watch(int fd, fd_set *set, int *high) {
    if (fd >= 0 && fd < FD_SETSIZE) {
        FD_SET(fd, set);
        if (fd > *high) {
            *high = fd;
        }
    }
}
bool configure(int fd) {
    return fd >= 0 && fd < FD_SETSIZE && fcntl(fd, F_SETFL, O_NONBLOCK) >= 0 &&
           fcntl(fd, F_SETFD, FD_CLOEXEC) >= 0;
}
} // namespace
PhoneChannel::PhoneChannel()
    : target_(), rx_(), tx_(), body_(), rxSize_(0), txSize_(0), txSent_(0), bodySize_(0),
      bodySent_(0), id_(0), refusedId_(0), lastMs_(0), peerMs_(0), inputClosed_(false),
      hello_(false), helloReply_(false), ack_(false), waitingAck_(false), requestEnd_(false),
      replyEnd_(false), endSent_(false) {
}
void PhoneChannel::close() {
    stream_.reset();
    request_.reset();
    rxSize_ = txSize_ = txSent_ = bodySize_ = bodySent_ = 0;
    id_ = refusedId_ = 0;
    inputClosed_ = false;
    hello_ = helloReply_ = ack_ = waitingAck_ = false;
    requestEnd_ = replyEnd_ = endSent_ = false;
}
void PhoneChannel::drop(const char *reason, int code) {
    nbt_logf("USB phone channel closed: %s (%d)", reason, code);
    close();
}
void PhoneChannel::attach(core::UniqueFd fd, const char *target, uint64_t now) {
    close();
    if (!configure(fd.get())) {
        nbt_logf("USB phone channel setup failed (fd %d, errno %d)", fd.get(), errno);
        return;
    }
    snprintf(target_, sizeof(target_), "%s", target);
    stream_ = std::move(fd);
    lastMs_ = now;
    nbt_logf("USB phone channel open; waiting for the phone's handshake");
}
void PhoneChannel::sets(fd_set *r, fd_set *w, int *high) {
    watch(stream_.get(), r, high);
    if (txSize_ || helloReply_ || refusedId_ || ack_ || (replyEnd_ && !endSent_ && !waitingAck_)) {
        watch(stream_.get(), w, high);
    }
    if (request_.valid()) {
        if (!waitingAck_ && !replyEnd_ && !txSize_) {
            watch(request_.get(), r, high);
        }
        if (bodySize_) {
            watch(request_.get(), w, high);
        }
    }
}
void PhoneChannel::queue(uint8_t kind, const uint8_t *data, size_t size) {
    txSize_ = phonewire::encode(tx_, kind, kind == phonewire::Hello ? 0 : id_, data, size);
    txSent_ = 0;
}
bool PhoneChannel::frame(WebServer &web, const phonewire::Frame &f, uint64_t now) {
    using namespace phonewire;
    if (f.kind == Hello) {
        if (f.size) {
            return false;
        }
        if (hello_) {
            web.usbDetached(now);
            request_.reset();
            if (!txSent_) {
                txSize_ = 0; // a frame partly sent is finished: cutting it would break the framing
            }
            bodySize_ = bodySent_ = 0;
            id_ = 0;
            inputClosed_ = ack_ = waitingAck_ = requestEnd_ = replyEnd_ = endSent_ = false;
        } else {
            nbt_logf("USB phone handshake received");
        }
        hello_ = helloReply_ = true;
        refusedId_ = 0;
        return true;
    }
    if (!hello_) {
        // The phone still holds a session this side ended (App Manager was
        // reopened, USB was lent to an application): its heartbeats and the
        // rest of its request are passed over, and a new request is answered
        // RESET at once, so that the phone starts over instead of waiting for
        // a reply that never comes. Nothing is served before HELLO.
        if (f.kind == Open) {
            refusedId_ = f.id;
            nbt_logf("USB phone request before a handshake: answered RESET");
        }
        return true;
    }
    if (f.kind == Heartbeat) {
        return true;
    }
    if (f.kind == Open) {
        if (f.id <= id_ || (id_ && !endSent_)) {
            return false;
        }
        int sockets[2];
        if (socketpair(AF_UNIX, SOCK_STREAM, 0, sockets)) {
            return false;
        }
        core::UniqueFd peer(sockets[0]), client(sockets[1]);
        if (!configure(peer.get()) || !web.acceptStream(std::move(client), target_, now)) {
            return false;
        }
        request_ = std::move(peer);
        id_ = f.id;
        bodySize_ = bodySent_ = 0;
        requestEnd_ = replyEnd_ = endSent_ = waitingAck_ = ack_ = inputClosed_ = false;
        return true;
    }
    if (!id_ || f.id != id_) {
        return false;
    }
    if (f.kind == Ack) {
        if (!waitingAck_) {
            return false;
        }
        waitingAck_ = false;
        return true;
    }
    if (f.kind == Data) {
        if (requestEnd_ || bodySize_ || ack_ || !f.size) {
            return false;
        }
        if (replyEnd_ || inputClosed_) {
            ack_ = true;
            return true;
        } // early HTTP refusal: drain this upload
        memcpy(body_, f.data, f.size);
        bodySize_ = f.size;
        bodySent_ = 0;
        return true;
    }
    if (f.kind == End) {
        if (requestEnd_ || bodySize_) {
            return false;
        }
        requestEnd_ = true;
        if (request_.valid()) {
            (void)shutdown(request_.get(), SHUT_WR);
        }
        return true;
    }
    if (f.kind == Reset) {
        request_.reset();
        bodySize_ = bodySent_ = 0;
        requestEnd_ = replyEnd_ = true;
        waitingAck_ = false;
        return true;
    }
    return false;
}
void PhoneChannel::poll(WebServer &web, uint64_t now) {
    if (!active()) {
        return;
    }
    if (now < lastMs_ || (hello_ && now - peerMs_ > 10000) ||
        (id_ && !endSent_ && now - lastMs_ > 120000)) {
        drop("timeout or clock moved backwards");
        return;
    }
    const ssize_t got = recv(stream_.get(), rx_ + rxSize_, sizeof(rx_) - rxSize_, 0);
    if (got > 0) {
        rxSize_ += static_cast<size_t>(got);
        lastMs_ = peerMs_ = now;
    } else if (!got || !again()) {
        drop(got ? "stream read failed" : "stream disconnected", got ? errno : 0);
        return;
    }
    phonewire::Frame f;
    int n = 0;
    while ((n = phonewire::decode(rx_, rxSize_, f)) > 0) {
        if (!frame(web, f, now)) {
            drop("protocol frame refused", f.kind);
            return;
        }
        rxSize_ -= static_cast<size_t>(n);
        memmove(rx_, rx_ + n, rxSize_);
    }
    if (n < 0) {
        drop("malformed frame");
        return;
    }
    if (bodySize_ && request_.valid()) {
        const ssize_t sent = send(request_.get(), body_ + bodySent_, bodySize_ - bodySent_, 0);
        if (sent > 0) {
            bodySent_ += static_cast<size_t>(sent);
        } else if (sent == 0 || !again()) {
            inputClosed_ = true;
            bodySent_ = bodySize_;
        }
        if (bodySent_ == bodySize_) {
            bodySent_ = bodySize_ = 0;
            ack_ = true;
        }
    }
    if (!txSize_) {
        if (helloReply_) {
            queue(phonewire::Hello, reinterpret_cast<const uint8_t *>(target_), strlen(target_));
            helloReply_ = false;
        } else if (refusedId_) {
            txSize_ = phonewire::encode(tx_, phonewire::Reset, refusedId_, NULL, 0);
            txSent_ = 0;
            refusedId_ = 0;
        } else if (ack_) {
            queue(phonewire::Ack);
            ack_ = false;
        } else if (replyEnd_ && !endSent_ && !waitingAck_) {
            queue(phonewire::End);
            endSent_ = true;
        } else if (request_.valid() && !waitingAck_ && !replyEnd_) {
            uint8_t data[phonewire::kPayload];
            const ssize_t count = recv(request_.get(), data, sizeof(data), 0);
            if (count > 0) {
                queue(phonewire::Data, data, static_cast<size_t>(count));
                waitingAck_ = true;
            } else if (!count) {
                replyEnd_ = true;
                request_.reset();
            } else if (!again()) {
                // A server refusing an upload can close with unread request bytes.
                // The logical HTTP parser still validates the full reply before reuse.
                replyEnd_ = true;
                request_.reset();
            }
        }
    }
    if (txSize_) {
        const ssize_t sent = send(stream_.get(), tx_ + txSent_, txSize_ - txSent_, 0);
        if (sent > 0) {
            txSent_ += static_cast<size_t>(sent);
            lastMs_ = now;
        } else if (!sent || !again()) {
            drop("stream write failed", sent ? errno : 0);
            return;
        }
        if (txSent_ == txSize_) {
            txSent_ = txSize_ = 0;
        }
    }
}
} // namespace worker
} // namespace nbt
