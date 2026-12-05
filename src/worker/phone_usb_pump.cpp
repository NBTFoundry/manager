// SPDX-License-Identifier: MPL-2.0
#include "nbt/usb/apple_mux.hpp"
#include "nbt/util.h"
#include "nbt/worker/phone_usb.hpp"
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
void PhoneUsb::run() {
    const char *fields[] = {
        "NBTFoundry", "Manager", "NBT Manager USB", "1", "https://nbtfoundry.github.io", carId_};
    core::UniqueFd stream;
    bool linked = false, writing = false, apple = false, offered = false;
    usb::AppleMux mux;
    core::UniqueFd peer;
    uint64_t opened = 0, progress = 0, nextOpen = 0;
    size_t readSent = 0;
    uint64_t nextSwitch = 0;
    while (!stopping()) {
        uint64_t now = 0;
        (void)nbt_monotonic_ms(&now);
        if (now >= nextSwitch) {
            port_.tick();
            if (!linked) {
                (void)port_.switchPhones(fields, 500);
            }
            nextSwitch = now + 1000;
        }
        if (!linked && now >= nextOpen) {
            nextOpen = now + 2000;
            usb::AccessoryInfo devices[8];
            const size_t count = port_.accessories(devices, 8);
            for (size_t i = 0; i < count; ++i) {
                // An earlier AOA identity may belong to Android Auto: require replug.
                if (devices[i].presentAtStart ||
                    (devices[i].vendor != 0x05ac && devices[i].product > 0x2d01)) {
                    continue;
                }
                if (port_.open(0, devices[i].key) != NBT_ACCESSORY_OK) {
                    continue;
                }
                int sockets[2];
                if (socketpair(AF_UNIX, SOCK_STREAM, 0, sockets)) {
                    port_.close(0);
                    break;
                }
                stream.reset(sockets[0]);
                peer.reset(sockets[1]);
                if (stream.get() >= FD_SETSIZE || fcntl(stream.get(), F_SETFL, O_NONBLOCK) ||
                    fcntl(stream.get(), F_SETFD, FD_CLOEXEC) ||
                    fcntl(peer.get(), F_SETFD, FD_CLOEXEC) || !port_.receive(0)) {
                    stream.reset();
                    port_.close(0);
                    break;
                }
                apple = devices[i].vendor == 0x05ac;
                if (apple) {
                    mux.start();
                }
                offered = false;
                opened = progress = now;
                linked = true;
                writing = false;
                readSent = 0;
                break;
            }
        }
        bool failed = false, waitingWrite = false, activity = false;
        if (linked) {
            if (!offered && (!apple || mux.ready())) {
                pthread_mutex_lock(&mutex_);
                pending_ = std::move(peer);
                pthread_mutex_unlock(&mutex_);
                offered = true;
            }
            failed = apple && ((!mux.ready() && now - opened > 10000) || now - progress > 120000);
            const uint8_t *data = NULL;
            size_t size = 0;
            uint32_t sequence = 0;
            if (port_.received(0, data, size, sequence)) {
                activity = true;
                if (apple) {
                    failed = !mux.ingest(data, size) || failed;
                    port_.release(0);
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
                        port_.release(0);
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
                const int done = port_.written(0);
                if (done >= 0) {
                    activity = true;
                    writing = false;
                    failed = done != NBT_ACCESSORY_OK || failed;
                }
            }
            if (!writing && !failed) {
                if (apple && !mux.output().empty()) {
                    failed = port_.write(0, &mux.output()[0], mux.outputSize()) != NBT_ACCESSORY_OK;
                    writing = !failed;
                    mux.sent();
                } else if (!apple || mux.writable()) {
                    uint8_t out[16384];
                    const size_t limit = apple ? mux.writable() : sizeof(out);
                    const ssize_t n = recv(stream.get(), out, limit, 0);
                    if (n > 0) {
                        activity = true;
                        failed =
                            apple ? !mux.send(out, static_cast<size_t>(n))
                                  : port_.write(0, out, static_cast<size_t>(n)) != NBT_ACCESSORY_OK;
                        writing = !apple && !failed;
                        progress = now;
                    } else if (!n || (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) {
                        failed = true;
                    }
                }
            }
            uint8_t reason = 0;
            char why[64];
            failed = port_.ended(0, reason, why, sizeof(why)) || failed;
        }
        if (failed) {
            if (apple) {
                finishApple(port_, mux, writing);
            }
            (void)shutdown(stream.get(), SHUT_RDWR);
            stream.reset();
            peer.reset();
            port_.close(0);
            linked = false;
            pthread_mutex_lock(&mutex_);
            pending_.reset();
            lost_ = true;
            pthread_mutex_unlock(&mutex_);
        }
        fd_set readers, writers;
        FD_ZERO(&readers);
        FD_ZERO(&writers);
        FD_SET(wakeRead_.get(), &readers);
        int highest = wakeRead_.get();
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
        struct timeval pause = {1, 0};
        if (activity || (linked && apple && !writing && !mux.output().empty())) {
            pause.tv_sec = 0;
        }
        (void)select(highest + 1, &readers, &writers, NULL, &pause);
        char wake[64];
        while (::read(wakeRead_.get(), wake, sizeof(wake)) > 0) {
        }
    }
    if (stream.valid()) {
        if (apple) {
            finishApple(port_, mux, writing);
        }
        (void)shutdown(stream.get(), SHUT_RDWR);
    }
    port_.close(0);
}
} // namespace worker
} // namespace nbt
