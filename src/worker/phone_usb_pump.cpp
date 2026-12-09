// SPDX-License-Identifier: MPL-2.0
#include "nbt/log.h"
#include "nbt/usb/apple_mux.hpp"
#include "nbt/util.h"
#include "nbt/worker/phone_usb_trace.hpp"
#include "nbt/worker/phone_wire.hpp"
#include "phone_usb_state.hpp"
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#include <utility>
namespace nbt {
namespace worker {
namespace {
// Releasing bulk pipes alone does not close the iPhone app's virtual TCP socket.
// Drain queued packets then its RST, with a bounded best-effort deadline. Never
// reset the device or wait indefinitely when the cable/driver has gone away.
void finishApple(usb::AccessoryPort &port, usb::AppleMux &mux, bool writing) {
    if (!mux.finish()) {
        return;
    }
    for (unsigned attempt = 0; attempt < 200; ++attempt) {
        if (writing) {
            const int done = port.written(0);
            if (done < 0) {
                usleep(1000);
                continue;
            }
            if (done != NBT_ACCESSORY_OK) {
                return;
            }
            writing = false;
        }
        if (mux.output().empty()) {
            return;
        }
        if (port.write(0, &mux.output()[0], mux.outputSize()) != NBT_ACCESSORY_OK) {
            return;
        }
        mux.sent();
        writing = true;
    }
}
} // namespace
void PhoneUsb::State::run() {
    const char *fields[] = {
        "NBTFoundry", "Manager", "NBT Manager USB", "1", "https://nbtfoundry.github.io", carId};
    core::UniqueFd stream;
    bool linked = false, writing = false, apple = false, offered = false;
    usb::AppleMux mux;
    core::UniqueFd peer;
    uint64_t opened = 0, progress = 0, refusedAt = 0, nextApple = 0;
    size_t readSent = 0;
    uint64_t fromPhone = 0, toPhone = 0; // for the debug log (phone_usb_trace.hpp)
    uint64_t nextSwitch = 0, nextOpen = 0, nextConnect = 0, handbackUntil = 0;
    bool active = false;
    for (;;) {
        uint64_t now = 0;
        (void)nbt_monotonic_ms(&now);
        bool ending = false;
        const bool enabled = desired(ending);
        if ((!enabled || ending) && active) {
            if (stream.valid()) {
                if (linked && apple) {
                    finishApple(port, mux, writing);
                }
                (void)shutdown(stream.get(), SHUT_RDWR);
            }
            stream.reset();
            peer.reset();
            port.stop();
            ownership.release();
            linked = writing = active = false;
            lost();
        }
        if (ending) {
            break;
        }
        if (enabled && !active && now >= nextConnect) {
            nextConnect = now + 2000;
            if (ownership.acquire(!yields)) {
                active = port.start("manager", wakeWrite.get(), true);
                if (active) {
                    handbackUntil = ownership.takeAccessoryApp() ? now + 4000 : 0;
                } else {
                    ownership.release();
                }
            }
        }
        bool cancelled = false;
        if (active && (!desired(cancelled) || cancelled)) {
            continue;
        }
        if (active) {
            pthread_mutex_lock(&mutex);
            const bool allowed = appleAllowed;
            pthread_mutex_unlock(&mutex);
            port.allowApple(allowed);
        }
        if (active && now >= nextSwitch) {
            port.tick();
            if (!linked && port.switchPhones(fields, 500)) {
                handbackUntil = 0; // the new enumeration already uses Manager's identity
            }
            nextSwitch = now + 1000;
        }
        if (active && !linked && now >= nextOpen) {
            nextOpen = now + 2000;
            usb::AccessoryInfo devices[8];
            const size_t count = port.accessories(devices, 8);
            if (!count) {
                nextOpen = now + 250;
            }
            for (size_t i = 0; i < count; ++i) {
                // The shared lease excludes an active accessory application.
                // A Manager phone may already be connected when this worker starts.
                // iPhones are listed only while allowed (docs/usb-phone-apple-access.md);
                // one that could not be opened is asked again after a while.
                const bool iphone = devices[i].vendor == 0x05ac;
                if (iphone ? now < nextApple : devices[i].product > 0x2d01) {
                    continue;
                }
                if (handbackUntil && now < handbackUntil && !iphone && devices[i].presentAtStart) {
                    // This is the previous owner's Android session. A reset
                    // returns the phone to normal USB, then switchPhones sends
                    // our identity. A failed reset is tried only once.
                    nbt_logf("USB phone returning from an accessory application");
                    handbackUntil = 0;
                    nextOpen = now + 1000;
                    (void)port.reset(devices[i].key);
                    break;
                }
                if (port.open(0, devices[i].key) != NBT_ACCESSORY_OK) {
                    if (iphone) {
                        nextApple = now + 15000;
                    }
                    continue;
                }
                int sockets[2];
                if (socketpair(AF_UNIX, SOCK_STREAM, 0, sockets)) {
                    port.close(0);
                    break;
                }
                stream.reset(sockets[0]);
                peer.reset(sockets[1]);
                phonewire::roomy(sockets[0]);
                phonewire::roomy(sockets[1]);
                if (stream.get() >= FD_SETSIZE || fcntl(stream.get(), F_SETFL, O_NONBLOCK) < 0 ||
                    fcntl(stream.get(), F_SETFD, FD_CLOEXEC) < 0 ||
                    fcntl(peer.get(), F_SETFD, FD_CLOEXEC) < 0 || !port.receive(0)) {
                    nbt_logf("USB phone socket setup failed (fd %d/%d, errno %d)", stream.get(),
                             peer.get(), errno);
                    stream.reset();
                    peer.reset();
                    port.close(0);
                    break;
                }
                apple = devices[i].vendor == 0x05ac;
                if (apple) {
                    mux.start();
                }
                offered = false;
                refusedAt = 0;
                opened = progress = now;
                linked = true;
                writing = false;
                readSent = 0;
                fromPhone = toPhone = 0;
                break;
            }
        }
        bool failed = false, waitingWrite = false, activity = false;
        if (linked) {
            // An iPhone's stream is offered once its app answered on the mux.
            if (!offered && (!apple || mux.ready())) {
                pthread_mutex_lock(&mutex);
                const bool taken = wanted && !quit;
                if (taken) {
                    pending = std::move(peer);
                    appleLinked = apple;
                }
                pthread_mutex_unlock(&mutex);
                traceTaken(taken);
                peer.reset();
                offered = true;
            }
            // The phone app is closed: ask again on the same link every 2 s.
            if (apple && mux.refused()) {
                if (!refusedAt) {
                    refusedAt = now;
                } else if (now - refusedAt >= 2000) {
                    failed = !mux.connect();
                    refusedAt = 0;
                    opened = now;
                }
            }
            failed =
                failed || (apple && ((!mux.ready() && !mux.refused() && now - opened > 10000) ||
                                     now - progress > 120000));
            const uint8_t *data = NULL;
            size_t size = 0;
            uint32_t sequence = 0;
            if (port.received(0, data, size, sequence)) {
                activity = true;
                traceFromPhone(fromPhone, readSent, data, size);
                if (apple) {
                    failed = !mux.ingest(data, size) || failed;
                    port.release(0);
                    progress = now;
                } else {
                    const ssize_t sent =
                        size == readSent ? 0
                                         : send(stream.get(), data + readSent, size - readSent, 0);
                    if (sent > 0) {
                        readSent += static_cast<size_t>(sent);
                    } else if (sent < 0 && errno != EAGAIN && errno != EWOULDBLOCK &&
                               errno != EINTR) {
                        failed = true;
                    }
                    if (readSent == size) {
                        port.release(0);
                        readSent = 0;
                    } else {
                        waitingWrite = true;
                    }
                }
            }
            if (apple && !mux.input().empty() && !failed) {
                const ssize_t sent = send(stream.get(), &mux.input()[0], mux.input().size(), 0);
                if (sent > 0) {
                    failed = !mux.consumed(static_cast<size_t>(sent));
                } else if (sent < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
                    failed = true;
                }
                waitingWrite = !mux.input().empty();
            }
            if (writing) {
                const int done = port.written(0);
                if (done >= 0) {
                    activity = true;
                    writing = false;
                    failed = done != NBT_ACCESSORY_OK || failed;
                }
            }
            if (!writing && !failed) {
                if (apple && !mux.output().empty()) {
                    failed = port.write(0, &mux.output()[0], mux.outputSize()) != NBT_ACCESSORY_OK;
                    writing = !failed;
                    mux.sent();
                } else if (!apple || mux.writable()) {
                    uint8_t out[16384];
                    const size_t limit = apple ? mux.writable() : sizeof(out);
                    const ssize_t n = recv(stream.get(), out, limit, 0);
                    if (n > 0) {
                        activity = true;
                        toPhone += static_cast<uint64_t>(n);
                        failed =
                            apple ? !mux.send(out, static_cast<size_t>(n))
                                  : port.write(0, out, static_cast<size_t>(n)) != NBT_ACCESSORY_OK;
                        writing = !apple && !failed;
                        progress = now;
                    } else if (!n || (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) {
                        failed = true;
                    }
                }
            }
            uint8_t reason = 0;
            char why[64];
            if (port.ended(0, reason, why, sizeof(why))) {
                nbt_logf("USB phone stream ended: %s (%u); retrying in 2 s", why,
                         static_cast<unsigned>(reason));
                failed = true;
            }
        }
        if (failed) {
            traceClosed(now - opened, fromPhone, toPhone);
            if (apple) {
                finishApple(port, mux, writing);
            }
            (void)shutdown(stream.get(), SHUT_RDWR);
            stream.reset();
            peer.reset();
            port.close(0);
            linked = false;
            nextOpen = now + 2000;
            pthread_mutex_lock(&mutex);
            pending.reset();
            disconnected = true;
            pthread_mutex_unlock(&mutex);
        }
        fd_set readers, writers;
        FD_ZERO(&readers);
        FD_ZERO(&writers);
        FD_SET(wakeRead.get(), &readers);
        int highest = wakeRead.get();
        if (stream.valid() && stream.get() < FD_SETSIZE) {
            if (!writing && (!apple || mux.writable())) {
                FD_SET(stream.get(), &readers);
            }
            if (waitingWrite) {
                FD_SET(stream.get(), &writers);
            }
            if (stream.get() > highest) {
                highest = stream.get();
            }
        }
        struct timeval pause = {!yields, yields * 250000}; // a yielding one looks often
        if (activity || (linked && apple && !writing && !mux.output().empty())) {
            pause.tv_sec = 0;
            pause.tv_usec = 0;
        }
        (void)select(highest + 1, &readers, &writers, NULL, &pause);
        char wake[64];
        while (::read(wakeRead.get(), wake, sizeof(wake)) > 0) {
        }
    }
    if (stream.valid()) {
        if (linked && apple) {
            finishApple(port, mux, writing);
        }
        (void)shutdown(stream.get(), SHUT_RDWR);
    }
    port.stop();
    ownership.release();
}
} // namespace worker
} // namespace nbt
