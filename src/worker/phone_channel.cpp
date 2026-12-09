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
    : target_(), rx_(), tx_(), body_(), bodySize_(), rxSize_(0), txSize_(0), txSent_(0),
      bodySent_(0), bodyHead_(0), bodyCount_(0), acks_(0), unacked_(0), window_(1), grant_(0),
      id_(0), refusedId_(0), lastMs_(0), peerMs_(0), openedMs_(0), bytesIn_(0), bytesOut_(0),
      inputClosed_(false), hello_(false), helloReply_(false), requestEnd_(false),
      requestShut_(false), replyEnd_(false), endSent_(false) {
}
void PhoneChannel::close() {
    stream_.reset();
    request_.reset();
    rxSize_ = txSize_ = txSent_ = 0;
    id_ = refusedId_ = 0;
    hello_ = helloReply_ = false;
    window_ = 1;
    grant_ = 0;
    request();
}
/* Nothing of a request is under way. */
void PhoneChannel::request() {
    bodySent_ = 0;
    bodyHead_ = bodyCount_ = acks_ = unacked_ = 0;
    inputClosed_ = requestEnd_ = requestShut_ = replyEnd_ = endSent_ = false;
}
/* A large transfer's size and time, for the debug log: what the cable carries. */
void PhoneChannel::finished(uint64_t now) {
    if (bytesIn_ + bytesOut_ >= 262144) {
        nbt_logf("USB phone request: %llu bytes in, %llu out, %llu ms, window %u",
                 static_cast<unsigned long long>(bytesIn_),
                 static_cast<unsigned long long>(bytesOut_),
                 static_cast<unsigned long long>(now - openedMs_), window_);
    }
    bytesIn_ = bytesOut_ = 0;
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
    if (txSize_ || helloReply_ || grant_ || refusedId_ || acks_ ||
        (replyEnd_ && !endSent_ && !unacked_)) {
        watch(stream_.get(), w, high);
    }
    if (request_.valid()) {
        if (unacked_ < window_ && !replyEnd_ && !txSize_) {
            watch(request_.get(), r, high);
        }
        if (bodyCount_) {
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
            id_ = 0;
            request();
        } else {
            nbt_logf("USB phone handshake received");
        }
        hello_ = helloReply_ = true;
        refusedId_ = 0;
        window_ = 1; // until this session's first request asks for more
        grant_ = 0;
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
        const bool offer = (f.id & phonewire::kWindowOfferMask) == phonewire::kWindowOffer;
        if (offerOnly_ && !id_ && !offer) { // an older app: as if nothing listened
            hello_ = false;
            return (refusedId_ = f.id) != 0; // RESET; an id is never 0 here
        }
        int sockets[2];
        if (socketpair(AF_UNIX, SOCK_STREAM, 0, sockets)) {
            return false;
        }
        core::UniqueFd peer(sockets[0]), client(sockets[1]);
        phonewire::roomy(peer.get());
        phonewire::roomy(client.get());
        if (!configure(peer.get()) || !web.acceptStream(std::move(client), target_, now)) {
            return false;
        }
        if (!id_ && offer) {
            const unsigned asked = (f.id >> 16) & 255;
            window_ = asked > phonewire::kWindow ? phonewire::kWindow : asked ? asked : 1;
            grant_ = window_ > 1 ? window_ : 0;
        }
        request_ = std::move(peer);
        id_ = f.id;
        request();
        openedMs_ = now;
        bytesIn_ = bytesOut_ = 0;
        return true;
    }
    if (!id_ || f.id != id_) {
        return false;
    }
    if (f.kind == Ack) {
        if (!unacked_) {
            return false;
        }
        --unacked_;
        return true;
    }
    if (f.kind == Data) {
        // The phone never has more than the window unanswered.
        if (requestEnd_ || bodyCount_ + acks_ >= window_ || !f.size) {
            return false;
        }
        bytesIn_ += f.size;
        if (replyEnd_ || inputClosed_) {
            ++acks_;
            return true;
        } // early HTTP refusal: drain this upload
        const unsigned slot = (bodyHead_ + bodyCount_) % phonewire::kWindow;
        memcpy(body_[slot], f.data, f.size);
        bodySize_[slot] = static_cast<uint16_t>(f.size);
        ++bodyCount_;
        return true;
    }
    if (f.kind == End) {
        if (requestEnd_) {
            return false;
        }
        requestEnd_ = true; // the socket's end follows the frames still waiting
        return true;
    }
    if (f.kind == Reset) {
        request_.reset();
        bodySent_ = 0;
        bodyHead_ = bodyCount_ = acks_ = unacked_ = 0;
        requestEnd_ = replyEnd_ = true;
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
    // Several rounds: a window of frames arrives, and leaves, at once.
    for (unsigned round = 0; round < 2 * phonewire::kWindow; ++round) {
        bool moved = false;
        const ssize_t got = recv(stream_.get(), rx_ + rxSize_, sizeof(rx_) - rxSize_, 0);
        if (got > 0) {
            rxSize_ += static_cast<size_t>(got);
            lastMs_ = peerMs_ = now;
            moved = true;
        } else if (!got || !again()) {
            drop(got ? "stream read failed" : "stream disconnected", got ? errno : 0);
            return;
        }
        phonewire::Frame f;
        int n = 0;
        size_t used = 0;
        while ((n = phonewire::decode(rx_ + used, rxSize_ - used, f)) > 0) {
            if (!frame(web, f, now)) {
                drop("protocol frame refused", f.kind);
                return;
            }
            used += static_cast<size_t>(n);
        }
        if (n < 0) {
            drop("malformed frame");
            return;
        }
        rxSize_ -= used;
        memmove(rx_, rx_ + used, rxSize_);
        while (bodyCount_) {
            // A request that ended or stopped reading: the rest of its upload is drained.
            const size_t size = bodySize_[bodyHead_];
            const ssize_t sent =
                inputClosed_ || !request_.valid()
                    ? static_cast<ssize_t>(size - bodySent_)
                    : send(request_.get(), body_[bodyHead_] + bodySent_, size - bodySent_, 0);
            if (sent > 0) {
                bodySent_ += static_cast<size_t>(sent);
            } else if (sent == 0 || !again()) {
                inputClosed_ = true;
                continue;
            } else {
                break;
            }
            if (bodySent_ == size) {
                bodySent_ = 0;
                bodyHead_ = (bodyHead_ + 1) % phonewire::kWindow;
                --bodyCount_;
                ++acks_;
                moved = true;
            }
        }
        if (requestEnd_ && !requestShut_ && !bodyCount_) {
            requestShut_ = true;
            if (request_.valid()) {
                (void)shutdown(request_.get(), SHUT_WR);
            }
        }
        if (!txSize_) {
            if (helloReply_) {
                queue(phonewire::Hello, reinterpret_cast<const uint8_t *>(target_),
                      strlen(target_));
                helloReply_ = false;
            } else if (refusedId_) {
                txSize_ = phonewire::encode(tx_, phonewire::Reset, refusedId_, NULL, 0);
                txSent_ = 0;
                refusedId_ = 0;
            } else if (grant_) {
                txSize_ = phonewire::encode(tx_, phonewire::Heartbeat, grant_, NULL, 0);
                txSent_ = 0;
                grant_ = 0;
            } else if (acks_) {
                queue(phonewire::Ack);
                --acks_;
            } else if (replyEnd_ && !endSent_ && !unacked_) {
                queue(phonewire::End);
                endSent_ = true;
                finished(now);
            } else if (request_.valid() && unacked_ < window_ && !replyEnd_) {
                uint8_t data[phonewire::kPayload];
                const ssize_t count = recv(request_.get(), data, sizeof(data), 0);
                if (count > 0) {
                    queue(phonewire::Data, data, static_cast<size_t>(count));
                    ++unacked_;
                    bytesOut_ += static_cast<uint64_t>(count);
                } else if (!count || !again()) {
                    // A server refusing an upload can close with unread request bytes.
                    // The logical HTTP parser still validates the full reply before reuse.
                    replyEnd_ = true;
                    request_.reset();
                    moved = true;
                }
            }
        }
        if (txSize_) {
            const ssize_t sent = send(stream_.get(), tx_ + txSent_, txSize_ - txSent_, 0);
            if (sent > 0) {
                txSent_ += static_cast<size_t>(sent);
                lastMs_ = now;
                moved = true;
            } else if (!sent || !again()) {
                drop("stream write failed", sent ? errno : 0);
                return;
            }
            if (txSent_ == txSize_) {
                txSent_ = txSize_ = 0;
            }
        }
        if (!moved) {
            break;
        }
    }
}
} // namespace worker
} // namespace nbt
