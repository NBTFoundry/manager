// SPDX-License-Identifier: MPL-2.0
#include "nbt/gamepad/relay.hpp"
#include "nbt/display/layer_manager.hpp"
#include "nbt/log.h"
#include "nbt/util.h"
#include <errno.h>
#include <poll.h>
#include <string.h>
#include <sys/socket.h>
namespace nbt {
namespace gamepad {
namespace {
// LayerManagerControl is a process per question: twice a second is enough to
// stop the pad when iDrive covers the application, and cheap next to a game.
const uint64_t kWatchMs = 500;
// While the application is shown: each question starts LayerManagerControl, a
// process every half second next to a game. Losing the panel is noticed later
// (the host stops the application then anyway); getting it back, as before.
const uint64_t kShownWatchMs = 3000;
bool same(const nbt_gamepad_wire_state &a, const nbt_gamepad_wire_state &b) {
    return a.connected == b.connected && a.buttons == b.buttons && a.lx == b.lx && a.ly == b.ly &&
           a.rx == b.rx && a.ry == b.ry && a.lt == b.lt && a.rt == b.rt && a.family == b.family &&
           a.pad == b.pad;
}
} // namespace
Relay::Relay()
    : mutex_(), socket_(), thread_(), watcher_(), path_(NBT_GAMEPAD_STATE_PATH), started_(false),
      stopping_(false), active_(false), focused_(false), family_(false), pads_(1), sentAt_(),
      sequence_(), sent_(), reader_() {
}
Relay::~Relay() {
    stop();
}
bool Relay::start(int fd, const char *path, bool family, unsigned pads) {
    core::UniqueFd incoming(fd);
    if (started_ || fd < 0) {
        return false;
    }
    socket_ = std::move(incoming);
    path_ = path ? path : NBT_GAMEPAD_STATE_PATH;
    family_ = family;
    pads_ = pads < 1 ? 1 : pads > NBT_GAMEPAD_PADS ? NBT_GAMEPAD_PADS : pads;
    stopping_ = active_ = focused_ = false;
    memset(sentAt_, 0, sizeof(sentAt_));
    memset(sent_, 0, sizeof(sent_));
    for (unsigned pad = 0; pad < NBT_GAMEPAD_PADS; ++pad) {
        sent_[pad].pad = static_cast<uint8_t>(pad);
    }
    int error = pthread_create(&watcher_, NULL, &watchEntry, this);
    if (!error) {
        error = pthread_create(&thread_, NULL, &entry, this);
        if (error) {
            {
                core::LockGuard guard(mutex_);
                stopping_ = true;
            }
            NBT_CHECK(pthread_join(watcher_, NULL) == 0);
        }
    }
    if (error) {
        nbt_logf("gamepad: relay thread failed (errno %d)", error);
        socket_.reset();
        return false;
    }
    started_ = true;
    nbt_logf("gamepad: relaying the manager's pads to the application");
    return true;
}
void Relay::setActive(bool active) {
    core::LockGuard guard(mutex_);
    active_ = active;
}
void Relay::stop() {
    if (!started_) {
        return;
    }
    {
        core::LockGuard guard(mutex_);
        stopping_ = true;
    }
    NBT_CHECK(pthread_join(thread_, NULL) == 0);
    NBT_CHECK(pthread_join(watcher_, NULL) == 0);
    started_ = false;
    socket_.reset();
}
void *Relay::entry(void *self) {
    static_cast<Relay *>(self)->run();
    return NULL;
}
void *Relay::watchEntry(void *self) {
    static_cast<Relay *>(self)->watch();
    return NULL;
}
void Relay::watch() {
    uint64_t askAt = 0;
    bool wasActive = false;
    for (;;) {
        bool active;
        {
            core::LockGuard guard(mutex_);
            if (stopping_) {
                break;
            }
            active = active_;
            if (!active) {
                focused_ = false;
            }
        }
        uint64_t now = 0;
        if (nbt_monotonic_ms(&now)) {
            break;
        }
        if (active && (!wasActive || now >= askAt)) {
            // -1: LayerManager gave no answer (busy, a failed spawn): keep the last one.
            const int holds = display::holds(display::kAppSurface);
            if (holds >= 0) {
                core::LockGuard guard(mutex_);
                focused_ = active_ && holds > 0;
            }
            askAt = now + (holds > 0 ? kShownWatchMs : kWatchMs);
        }
        wasActive = active;
        (void)poll(NULL, 0, 20);
    }
}
void Relay::run() {
    for (;;) {
        bool shown;
        {
            core::LockGuard guard(mutex_);
            if (stopping_) {
                break;
            }
            shown = active_ && focused_;
        }
        uint64_t now = 0;
        if (nbt_monotonic_ms(&now)) {
            break;
        }
        bool failed = false;
        for (unsigned pad = 0; pad < pads_ && !failed; ++pad) {
            nbt_gamepad_wire_state state;
            memset(&state, 0, sizeof(state));
            state.pad = static_cast<uint8_t>(pad);
            if (shown) {
                state = reader_.read(path_, pad, now);
                if (!family_) {
                    state.family = 0;
                }
            }
            if (!same(state, sent_[pad]) || now >= sentAt_[pad] + 100) {
                state.sequence = sequence_[pad]++;
                uint8_t bytes[NBT_GAMEPAD_WIRE_SIZE];
                if (nbt_gamepad_wire_encode(&state, bytes, sizeof(bytes)) > 0) {
                    const ssize_t n = send(socket_.get(), bytes, sizeof(bytes), MSG_DONTWAIT);
                    // A reader that falls behind (ENOBUFS on io-pkt) is not a closed socket.
                    if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR &&
                        errno != ENOBUFS) {
                        nbt_logf("gamepad: sending to the application failed (errno %d); relay "
                                 "stopped",
                                 errno);
                        failed = true;
                    }
                }
                sent_[pad] = state;
                sentAt_[pad] = now;
            }
        }
        if (failed) {
            break;
        }
        (void)poll(NULL, 0, 5);
    }
}
} // namespace gamepad
} // namespace nbt
