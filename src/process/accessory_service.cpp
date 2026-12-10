// SPDX-License-Identifier: MPL-2.0
// AccessoryService: the application's requests (nbt/process/accessory_service.hpp).
// What USB did, passed on: accessory_pump.cpp.
#include "nbt/process/accessory_service.hpp"

#include "nbt/log.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

namespace nbt {
namespace process {
AccessoryService::AccessoryService()
    : app_(), fd_(-1), wake_(), reader_(), pump_(), readerRunning_(false), pumpRunning_(false),
      stopping_(false), ready_(false), leased_(false), session_(0), send_(), links_(), port_(),
      identity_(), fields_(), told_(), toldCount_(0), toldSession_(0), frame_(NULL), out_(NULL) {
    wake_[0] = wake_[1] = -1;
    pthread_mutex_init(&send_, NULL);
    pthread_mutex_init(&links_, NULL);
}

AccessoryService::~AccessoryService() {
    stop();
    free(frame_);
    free(out_);
    pthread_mutex_destroy(&links_);
    pthread_mutex_destroy(&send_);
}

bool AccessoryService::acquire() {
    bool acquired = leased_;
    // Only the detached app host waits for a preceding owner's asynchronous
    // teardown (NBT Manager's door lets go within a quarter of a second).
    // Manager's worker/control loop never waits here.
    for (unsigned attempt = 0; attempt < 60 && !acquired; ++attempt) {
        acquired = ownership_.acquire();
        if (!acquired) {
            usleep(50000);
        }
    }
    if (!acquired) {
        nbt_logf("host %s: USB in use; release USB phone access or stop the accessory app", app_);
    }
    leased_ = acquired;
    return acquired;
}

bool AccessoryService::start(const char *app, int fd, bool required) {
    stop();
    if (!app || strlen(app) >= sizeof(app_)) {
        return false;
    }
    memcpy(app_, app, strlen(app) + 1);
    if (required && !acquire()) {
        return false;
    }
    if (!frame_) {
        frame_ = static_cast<uint8_t *>(malloc(NBT_ACCESSORY_FRAME_MAX));
        out_ = static_cast<uint8_t *>(malloc(NBT_ACCESSORY_FRAME_MAX));
    }
    if (fd < 0 || !frame_ || !out_ || pipe(wake_)) {
        ownership_.release();
        leased_ = false;
        return false;
    }
    fd_ = fd;
    stopping_ = ready_ = false;
    toldCount_ = 0;
    for (int i = 0; i < 3; ++i) {
        const int f = i == 0 ? fd_ : wake_[i - 1];
        (void)fcntl(f, F_SETFD, FD_CLOEXEC);
    }
    (void)fcntl(wake_[0], F_SETFL, O_NONBLOCK);
    (void)fcntl(wake_[1], F_SETFL, O_NONBLOCK);
    // The host's signals stay with its loop.
    sigset_t all, previous;
    sigfillset(&all);
    pthread_sigmask(SIG_SETMASK, &all, &previous);
    pumpRunning_ = pthread_create(&pump_, NULL, &AccessoryService::pumpMain, this) == 0;
    readerRunning_ =
        pumpRunning_ && pthread_create(&reader_, NULL, &AccessoryService::readMain, this) == 0;
    pthread_sigmask(SIG_SETMASK, &previous, NULL);
    if (!readerRunning_) {
        fd_ = -1; // the caller's still
        stop();
        return false;
    }
    return true;
}

void AccessoryService::stop() {
    stopping_ = true;
    if (fd_ >= 0) {
        (void)shutdown(fd_, SHUT_RDWR); // the reader returns, a send fails
    }
    if (wake_[1] >= 0) {
        const char byte = 0;
        (void)!write(wake_[1], &byte, 1);
    }
    if (readerRunning_) {
        pthread_join(reader_, NULL);
        readerRunning_ = false;
    }
    if (pumpRunning_) {
        pthread_join(pump_, NULL);
        pumpRunning_ = false;
    }
    port_.stop();
    ownership_.release();
    leased_ = false;
    int *const fds[] = {&fd_, &wake_[0], &wake_[1]};
    for (unsigned i = 0; i < 3; ++i) {
        if (*fds[i] >= 0) {
            ::close(*fds[i]);
            *fds[i] = -1;
        }
    }
}

void *AccessoryService::readMain(void *self) {
    static_cast<AccessoryService *>(self)->readLoop();
    return NULL;
}

void *AccessoryService::pumpMain(void *self) {
    static_cast<AccessoryService *>(self)->pumpLoop();
    return NULL;
}

bool AccessoryService::readAll(uint8_t *data, size_t size) {
    while (size) {
        const ssize_t n = recv(fd_, data, size, 0);
        if (n <= 0 && !(n < 0 && errno == EINTR)) {
            return false;
        }
        if (n > 0) {
            data += n;
            size -= static_cast<size_t>(n);
        }
    }
    return true;
}

void AccessoryService::readLoop() {
    unsigned malformed = 0;
    while (!stopping_) {
        if (!readAll(frame_, 4)) {
            break; // the application ended, or stop()
        }
        const long size = nbt_accessory_wire_size(frame_);
        if (size < 0) {
            nbt_logf("host %s: accessory: a frame of a wrong size: the stream is closed", app_);
            break;
        }
        if (!readAll(frame_ + 4, static_cast<size_t>(size))) {
            break;
        }
        nbt_accessory_frame f;
        if (nbt_accessory_wire_decode(frame_ + 4, static_cast<size_t>(size), &f)) {
            if (malformed++ < 8) {
                nbt_logf("host %s: accessory: a malformed frame ignored", app_);
            }
            continue;
        }
        handle(f);
    }
    stopping_ = true;
    const char byte = 0;
    (void)!write(wake_[1], &byte, 1);
}

void AccessoryService::hello(const nbt_accessory_frame &f) {
    const char *fields[NBT_ACCESSORY_FIELDS];
    uint8_t flags = 0;
    if (nbt_accessory_identity_parse(f.body, f.size, fields)) {
        tell(NBT_ACCESSORY_READY, NBT_ACCESSORY_NO_LINK, NBT_ACCESSORY_MALFORMED, f.value, &flags,
             1);
        return;
    }
    const bool again = ready_;
    if (again) {
        // A new session on the same stream (the application's process was
        // restarted): the earlier one's links go, the accessories are told again.
        ready_ = false;
        pthread_mutex_lock(&links_);
        port_.restart();
        pthread_mutex_unlock(&links_);
    } else if (!acquire() || !port_.start(app_, wake_[1])) {
        tell(NBT_ACCESSORY_READY, NBT_ACCESSORY_NO_LINK, NBT_ACCESSORY_UNAVAILABLE, f.value, &flags,
             1);
        return;
    }
    for (unsigned i = 0; i < NBT_ACCESSORY_FIELDS; ++i) {
        memcpy(identity_[i], fields[i], strlen(fields[i]) + 1);
        fields_[i] = identity_[i];
    }
    nbt_logf("host %s: accessory: %s as '%s' / '%s'", app_, again ? "a new session" : "ready",
             identity_[0], identity_[1]);
    flags = port_.driverClaimed() ? NBT_ACCESSORY_DRIVER_CLAIMED : 0;
    tell(NBT_ACCESSORY_READY, NBT_ACCESSORY_NO_LINK, NBT_ACCESSORY_OK, f.value, &flags, 1);
    session_ = session_ + 1; // after READY: what the pump tells next belongs to this session
    ready_ = true;
    const char byte = 0;
    (void)!write(wake_[1], &byte, 1);
}

void AccessoryService::handle(const nbt_accessory_frame &f) {
    char key[NBT_ACCESSORY_KEY_MAX + 1] = "";
    if ((f.kind == NBT_ACCESSORY_OPEN || f.kind == NBT_ACCESSORY_RESET) &&
        !nbt_accessory_key_check(f.body, f.size)) {
        memcpy(key, f.body, f.size);
        key[f.size] = 0;
    }
    if (f.kind == NBT_ACCESSORY_HELLO) {
        hello(f);
        return;
    }
    const uint8_t gate = !ready_ ? NBT_ACCESSORY_NO_HELLO : NBT_ACCESSORY_OK;
    switch (f.kind) {
    case NBT_ACCESSORY_SWITCH: {
        const unsigned switched = gate ? 0u : port_.switchPhones(fields_, f.value);
        if (switched) {
            ownership_.markAccessoryApp();
        }
        tell(NBT_ACCESSORY_SWITCHED, NBT_ACCESSORY_NO_LINK, gate, switched);
        break;
    }
    case NBT_ACCESSORY_OPEN: {
        const uint8_t opened = gate      ? gate
                               : !key[0] ? NBT_ACCESSORY_MALFORMED
                                         : port_.open(f.link, key);
        if (opened == NBT_ACCESSORY_OK) {
            ownership_.markAccessoryApp();
        }
        tell(NBT_ACCESSORY_OPENED, f.link, opened);
        break;
    }
    case NBT_ACCESSORY_RECEIVE:
        if (gate || !port_.receive(f.link)) {
            static const char kWhy[] = "not open or already receiving";
            tell(NBT_ACCESSORY_ENDED, f.link, gate ? gate : NBT_ACCESSORY_NOT_OPEN, 0,
                 reinterpret_cast<const uint8_t *>(kWhy), sizeof(kWhy) - 1);
        }
        break;
    case NBT_ACCESSORY_WRITE: {
        const uint8_t r = gate ? gate : port_.write(f.link, f.body, f.size);
        if (r) {
            tell(NBT_ACCESSORY_WRITTEN, f.link, r); // else the pump tells when it is done
        }
        break;
    }
    case NBT_ACCESSORY_ABORT:
        port_.abort(f.link);
        break;
    case NBT_ACCESSORY_CLOSE:
        pthread_mutex_lock(&links_);
        port_.close(f.link);
        pthread_mutex_unlock(&links_);
        tell(NBT_ACCESSORY_CLOSED, f.link, NBT_ACCESSORY_OK);
        break;
    case NBT_ACCESSORY_RESET:
        tell(NBT_ACCESSORY_RESET_DONE, NBT_ACCESSORY_NO_LINK,
             gate      ? gate
             : !key[0] ? NBT_ACCESSORY_MALFORMED
                       : port_.reset(key),
             0, f.body, f.size);
        break;
    default: // a host-to-application kind: ignored
        break;
    }
}

bool AccessoryService::tell(uint8_t kind, uint8_t link, uint8_t argument, uint32_t value,
                            const uint8_t *body, size_t size) {
    pthread_mutex_lock(&send_);
    const int n = nbt_accessory_wire_encode(kind, link, argument, value, body, size, out_,
                                            NBT_ACCESSORY_FRAME_MAX);
    bool ok = n > 0;
    for (int at = 0; ok && at < n;) {
        const ssize_t sent = send(fd_, out_ + at, static_cast<size_t>(n - at), MSG_NOSIGNAL);
        if (sent > 0) {
            at += static_cast<int>(sent);
        } else if (!(sent < 0 && errno == EINTR)) {
            ok = false;
        }
    }
    pthread_mutex_unlock(&send_);
    return ok;
}
} // namespace process
} // namespace nbt
