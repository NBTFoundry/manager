// SPDX-License-Identifier: MPL-2.0
#include "nbt/gamepad/service.hpp"
#include "nbt/log.h"
#include "nbt/storage/byte_lock.hpp"
#include "nbt/util.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <string.h>
#include <sys/socket.h>
namespace nbt {
namespace gamepad {
namespace {
// The car never logged why the service did not start (dev86, dev89).
bool failed(const char *step) {
    nbt_logf("gamepad: %s failed (errno %d)", step, errno);
    return false;
}
/* Non-blocking and close-on-exec, read back. fcntl's set commands promise only
 * "a value other than -1" on success: on the car a socket's F_SETFL with the
 * flags F_GETFL gave returned neither 0 nor -1 (errno 0, log 2026-11-18). */
bool nonBlockingPrivate(int fd, const char *step) {
    const int flags = fcntl(fd, F_GETFL);
    if (flags == -1 ||
        ((flags & O_NONBLOCK) == 0 && fcntl(fd, F_SETFL, flags | O_NONBLOCK) == -1) ||
        fcntl(fd, F_SETFD, FD_CLOEXEC) == -1) {
        return failed(step);
    }
    const int now = fcntl(fd, F_GETFL), fdFlags = fcntl(fd, F_GETFD);
    if (now == -1 || fdFlags == -1 || !(now & O_NONBLOCK) || !(fdFlags & FD_CLOEXEC)) {
        nbt_logf("gamepad: %s not applied (flags %#x, fd flags %#x, errno %d)", step,
                 static_cast<unsigned>(now), static_cast<unsigned>(fdFlags), errno);
        return false;
    }
    return true;
}
} // namespace
Service::Service()
    : mutex_(), socket_(), lock_(), usb_(), fs_(NULL), thread_(), started_(false), stopping_(false),
      connected_(false), done_(false), retryAt_(0), sentAt_(), sequence_(), published_(),
      warned_(0), state_(), family_(), gip_(), report_() {
    for (unsigned pad = 0; pad < NBT_GAMEPAD_PADS; ++pad) {
        state_[pad].pad = static_cast<uint8_t>(pad);
        family_[pad] = Unsupported;
    }
}
Service::~Service() {
    stop();
}
bool Service::socket(int &host, int &child) {
    int pair[2];
    if (socketpair(AF_UNIX, SOCK_DGRAM, 0, pair)) {
        return failed("socketpair");
    }
    core::UniqueFd a(pair[0]), b(pair[1]);
    for (unsigned i = 0; i < 2; ++i) {
        if (!nonBlockingPrivate(pair[i], "socket flags")) {
            return false;
        }
    }
    host = a.release();
    child = b.release();
    return true;
}
bool Service::start(nbt_fs *fs, int fd, std::unique_ptr<UsbTransport> usb, const char *statePath) {
    core::UniqueFd incoming(fd);
    if (started_ || !fs || !usb || fd < 0) {
        nbt_logf("gamepad: service not started (%s)",
                 !usb ? "no USB on this system" : "invalid arguments");
        return false;
    }
    // The descriptor is socket()'s datagram end; its type is not checked again
    // (getsockopt(SO_TYPE) had never run on the car).
    if (!nonBlockingPrivate(fd, "service socket flags")) {
        return false;
    }
    lock_.reset(nbt_fs_open(fs, NBT_FS_GAMEPAD_LOCK, "manager", NULL, NBT_FS_OPEN_LOCK));
    if (!lock_.valid()) {
        return failed("opening state/manager/gamepad.lock");
    }
    fs_ = fs;
    stopping_ = false;
    done_ = false;
    retryAt_ = 0;
    memset(sentAt_, 0, sizeof(sentAt_));
    if (statePath && !published_.open(statePath)) {
        (void)failed("opening the shared pad state (applications get no pad)");
    }
    socket_ = std::move(incoming);
    usb_ = std::move(usb);
    const int threadError = pthread_create(&thread_, NULL, &entry, this);
    if (threadError) {
        errno = threadError;
        (void)failed("service thread");
        socket_.reset();
        lock_.reset();
        usb_.reset();
        return false;
    }
    started_ = true;
    nbt_logf("gamepad: service ready for the GUI and the applications");
    return true;
}
bool Service::stop(unsigned waitMs) {
    if (!started_) {
        return true;
    }
    {
        core::LockGuard guard(mutex_);
        stopping_ = true;
    }
    if (waitMs > 0) {
        uint64_t start = 0;
        if (!nbt_monotonic_ms(&start)) {
            for (;;) {
                {
                    core::LockGuard guard(mutex_);
                    if (done_) {
                        break;
                    }
                }
                uint64_t now = 0;
                if (nbt_monotonic_ms(&now) || now < start || now - start >= waitMs) {
                    nbt_logf("gamepad: service stop timed out after %u ms", waitMs);
                    return false;
                }
                (void)poll(NULL, 0, 10);
            }
        }
    }
    NBT_CHECK(pthread_join(thread_, NULL) == 0);
    started_ = false;
    usb_.reset();
    socket_.reset();
    lock_.reset();
    return true;
}
Service::Report Service::report() const {
    core::LockGuard guard(mutex_);
    return report_;
}
void Service::refresh() {
    Report r;
    memset(&r, 0, sizeof(r));
    r.running = true;
    r.owner = connected_;
    r.lockRefused = (warned_ & kOwnershipWarned) != 0;
    for (unsigned pad = 0; pad < NBT_GAMEPAD_PADS; ++pad) {
        r.pads[pad].family = connected_ ? family_[pad] : Unsupported;
        if (r.pads[pad].family != Unsupported) {
            r.pads[pad].vendor = usb_->vendor(pad);
            r.pads[pad].product = usb_->product(pad);
        }
    }
    r.problem = usb_->problem();
    core::LockGuard guard(mutex_);
    report_ = r;
}
void *Service::entry(void *self) {
    static_cast<Service *>(self)->run();
    return NULL;
}
bool Service::acquire() {
    const bool owned = storage::ByteLock::set(lock_.get(), F_WRLCK, 0);
    warn(kOwnershipWarned, owned, "USB ownership lock (another process may hold the USB)");
    if (!owned) {
        return false;
    }
    if (!usb_->start()) {
        NBT_CHECK(storage::ByteLock::set(lock_.get(), F_UNLCK, 0));
        return false;
    }
    connected_ = true;
    nbt_logf("gamepad: USB service acquired by the GUI");
    return true;
}
void Service::disconnect() {
    if (connected_) {
        usb_->stop();
        connected_ = false;
        NBT_CHECK(storage::ByteLock::set(lock_.get(), F_UNLCK, 0));
        nbt_logf("gamepad: USB service detached");
    }
    for (unsigned pad = 0; pad < NBT_GAMEPAD_PADS; ++pad) {
        memset(&state_[pad], 0, sizeof(state_[pad]));
        state_[pad].pad = static_cast<uint8_t>(pad);
        family_[pad] = Unsupported;
    }
}
void Service::warn(unsigned bit, bool ok, const char *step) {
    if (ok) {
        warned_ &= ~bit;
    } else if (!(warned_ & bit)) { // once per failure streak: retried every 5 to 500 ms
        warned_ |= bit;
        (void)failed(step);
    }
}
void Service::deliver(unsigned pad, uint64_t now) {
    uint8_t bytes[NBT_GAMEPAD_WIRE_SIZE];
    nbt_gamepad_wire_state &state = state_[pad];
    state.sequence = sequence_[pad]++;
    published_.publish(state, now);
    if (nbt_gamepad_wire_encode(&state, bytes, sizeof(bytes)) > 0) {
        // Never waits for the GUI: its loop can block for seconds (LayerManager,
        // the worker), and a blocked send would stop the record the
        // applications' hosts read, which they then take as an unplugged pad.
        const ssize_t n = send(socket_.get(), bytes, sizeof(bytes), MSG_DONTWAIT);
        // A full datagram receiver gives ENOBUFS on BSD-derived stacks such as
        // QNX's io-pkt: a reader that falls behind, not a closed socket.
        if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR &&
            errno != ENOBUFS) {
            (void)failed("sending to the GUI; service stopped");
            core::LockGuard guard(mutex_);
            stopping_ = true;
        }
    }
    sentAt_[pad] = now;
}
namespace {
/* The PS4's own player colours: blue, then red. */
const uint8_t kLightBars[NBT_GAMEPAD_PADS][3] = {{0x00, 0x00, 0x40}, {0x40, 0x00, 0x00}};
} // namespace
bool Service::serve(unsigned pad) {
    nbt_gamepad_wire_state &state = state_[pad];
    Family &family = family_[pad];
    uint8_t bytes[64];
    size_t size = 0;
    const int result = usb_->poll(pad, bytes, size);
    if (result < 0) { // this pad only: the others stay open
        const bool was = family != Unsupported || state.connected;
        memset(&state, 0, sizeof(state));
        state.pad = static_cast<uint8_t>(pad);
        family = Unsupported;
        return was;
    }
    bool changed = false;
    if (family != usb_->family(pad)) {
        family = usb_->family(pad);
        gip_[pad].reset(usb_->vendor(pad), usb_->product(pad));
        // Cosmetic, so a failure only logs.
        uint8_t led[64];
        const uint8_t *c = kLightBars[pad];
        if (family == DualShock4 &&
            !usb_->write(pad, led, dualShock4LightBar(led, c[0], c[1], c[2]))) {
            nbt_logf("gamepad: DualShock 4 light bar not set (pad %u)", pad + 1);
        }
        if (family != Unsupported) {
            nbt_logf("gamepad: pad %u is %04x:%04x", pad + 1, usb_->vendor(pad),
                     usb_->product(pad));
        }
    }
    if (result > 0) {
        changed = (family == Gip ? gip_[pad].feed(bytes, size, state)
                                 : decodeSony(family, bytes, size, state)) > 0;
        state.pad = static_cast<uint8_t>(pad); // the decoders replace the state
    }
    if (family == Gip && (size = gip_[pad].output(bytes)) && !usb_->write(pad, bytes, size)) {
        usb_->close(pad);
        memset(&state, 0, sizeof(state));
        state.pad = static_cast<uint8_t>(pad);
        family = Unsupported;
        changed = true;
    }
    return changed;
}
void Service::run() {
    for (;;) {
        {
            core::LockGuard guard(mutex_);
            if (stopping_) {
                break;
            }
        }
        uint64_t now = 0;
        if (nbt_monotonic_ms(&now)) {
            break;
        }
        if (!connected_ && now >= retryAt_) {
            (void)acquire();
            retryAt_ = now + 500;
        }
        for (unsigned pad = 0; pad < NBT_GAMEPAD_PADS; ++pad) {
            bool changed = connected_ && serve(pad);
            nbt_gamepad_wire_state &state = state_[pad];
            // The decoders replace the state: the family is set on each delivery.
            const Family family = family_[pad];
            const uint8_t wireFamily = family == Gip          ? NBT_GAMEPAD_FAMILY_XBOX
                                       : family == DualShock4 ? NBT_GAMEPAD_FAMILY_DUALSHOCK4
                                       : family == DualSense  ? NBT_GAMEPAD_FAMILY_DUALSENSE
                                                              : NBT_GAMEPAD_FAMILY_UNKNOWN;
            const uint8_t shown = state.connected ? wireFamily : 0;
            changed = changed || shown != state.family;
            state.family = shown;
            if (changed || now >= sentAt_[pad] + 100) {
                deliver(pad, now);
            }
        }
        refresh();
        // Applications cannot send commands over this input-only capability.
        uint8_t discard[1];
        for (unsigned i = 0; i < 8; ++i) {
            if (recv(socket_.get(), discard, sizeof(discard), 0) < 0) {
                break;
            }
        }
        (void)poll(NULL, 0, 5);
    }
    disconnect();
    core::LockGuard guard(mutex_);
    memset(&report_, 0, sizeof(report_));
    done_ = true;
}
} // namespace gamepad
} // namespace nbt
