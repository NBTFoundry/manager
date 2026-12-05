// SPDX-License-Identifier: MPL-2.0
#include "nbt/log.h"
#include "nbt/util.h"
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
void PhoneUsb::State::run() {
    const char *fields[] = {
        "NBTFoundry", "Manager", "NBT Manager USB", "1", "https://nbtfoundry.github.io", carId};
    core::UniqueFd stream;
    bool linked = false, writing = false;
    size_t readSent = 0;
    uint64_t nextSwitch = 0, nextOpen = 0, nextConnect = 0;
    bool active = false;
    for (;;) {
        uint64_t now = 0;
        (void)nbt_monotonic_ms(&now);
        bool ending = false;
        const bool enabled = desired(ending);
        if ((!enabled || ending) && active) {
            if (stream.valid()) {
                (void)shutdown(stream.get(), SHUT_RDWR);
            }
            stream.reset();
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
            if (ownership.acquire()) {
                active = port.start("manager", wakeWrite.get());
                if (!active) {
                    ownership.release();
                }
            }
        }
        bool cancelled = false;
        if (active && (!desired(cancelled) || cancelled)) {
            continue;
        }
        if (active && now >= nextSwitch) {
            port.tick();
            if (!linked) {
                (void)port.switchPhones(fields, 500);
            }
            nextSwitch = now + 1000;
        }
        if (active && !linked && now >= nextOpen) {
            nextOpen = now + 2000;
            usb::AccessoryInfo devices[8];
            const size_t count = port.accessories(devices, 8);
            for (size_t i = 0; i < count; ++i) {
                // The shared lease excludes an active accessory application.
                // A Manager phone may already be connected when this worker starts.
                if (devices[i].product > 0x2d01) {
                    continue;
                }
                if (port.open(0, devices[i].key) != NBT_ACCESSORY_OK) {
                    continue;
                }
                int sockets[2];
                if (socketpair(AF_UNIX, SOCK_STREAM, 0, sockets)) {
                    port.close(0);
                    break;
                }
                stream.reset(sockets[0]);
                core::UniqueFd peer(sockets[1]);
                if (stream.get() >= FD_SETSIZE || fcntl(stream.get(), F_SETFL, O_NONBLOCK) < 0 ||
                    fcntl(stream.get(), F_SETFD, FD_CLOEXEC) < 0 ||
                    fcntl(peer.get(), F_SETFD, FD_CLOEXEC) < 0 || !port.receive(0)) {
                    nbt_logf("USB phone socket setup failed (fd %d/%d, errno %d)", stream.get(),
                             peer.get(), errno);
                    stream.reset();
                    port.close(0);
                    break;
                }
                pthread_mutex_lock(&mutex);
                if (wanted && !quit) {
                    pending = std::move(peer);
                }
                pthread_mutex_unlock(&mutex);
                linked = true;
                writing = false;
                readSent = 0;
                break;
            }
        }
        bool failed = false, waitingWrite = false;
        if (linked) {
            const uint8_t *data = NULL;
            size_t size = 0;
            uint32_t sequence = 0;
            if (port.received(0, data, size, sequence)) {
                const ssize_t sent =
                    size == readSent ? 0 : send(stream.get(), data + readSent, size - readSent, 0);
                if (sent > 0) {
                    readSent += static_cast<size_t>(sent);
                } else if (sent < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
                    failed = true;
                }
                if (readSent == size) {
                    port.release(0);
                    readSent = 0;
                } else {
                    waitingWrite = true;
                }
            }
            if (writing) {
                const int done = port.written(0);
                if (done >= 0) {
                    writing = false;
                    failed = done != NBT_ACCESSORY_OK || failed;
                }
            }
            if (!writing && !failed) {
                uint8_t out[16384];
                const ssize_t n = recv(stream.get(), out, sizeof(out), 0);
                if (n > 0) {
                    failed = port.write(0, out, static_cast<size_t>(n)) != NBT_ACCESSORY_OK;
                    writing = !failed;
                } else if (!n || (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) {
                    failed = true;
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
            (void)shutdown(stream.get(), SHUT_RDWR);
            stream.reset();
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
            if (!writing) {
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
        (void)select(highest + 1, &readers, &writers, NULL, &pause);
        char wake[64];
        while (::read(wakeRead.get(), wake, sizeof(wake)) > 0) {
        }
    }
    if (stream.valid()) {
        (void)shutdown(stream.get(), SHUT_RDWR);
    }
    port.stop();
    ownership.release();
}
} // namespace worker
} // namespace nbt
