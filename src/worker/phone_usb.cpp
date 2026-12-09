// SPDX-License-Identifier: MPL-2.0
#include "nbt/log.h"
#include "nbt/util.h"
#include "phone_usb_state.hpp"
#include <fcntl.h>
#include <new>
#include <string.h>
#include <sys/select.h>
#include <unistd.h>
#include <utility>
namespace nbt {
namespace worker {
PhoneUsb::State::State(const char *id)
    : mutex(), wanted(true), quit(false), disconnected(false), appleAllowed(false),
      appleLinked(false), yields(false), yieldUntil(0), carId() {
    pthread_mutex_init(&mutex, NULL);
    memcpy(carId, id, 33);
}
PhoneUsb::State::~State() {
    pthread_mutex_destroy(&mutex);
}
bool PhoneUsb::State::initialize() {
    int wake[2];
    if (pipe(wake)) {
        return false;
    }
    wakeRead.reset(wake[0]);
    wakeWrite.reset(wake[1]);
    return wake[0] < FD_SETSIZE && fcntl(wake[0], F_SETFL, O_NONBLOCK) >= 0 &&
           fcntl(wake[1], F_SETFL, O_NONBLOCK) >= 0 && fcntl(wake[0], F_SETFD, FD_CLOEXEC) >= 0 &&
           fcntl(wake[1], F_SETFD, FD_CLOEXEC) >= 0;
}
void PhoneUsb::State::signal() {
    const char byte = 0;
    (void)!write(wakeWrite.get(), &byte, 1);
}
bool PhoneUsb::State::desired(bool &ending) {
    pthread_mutex_lock(&mutex);
    ending = quit;
    bool value = wanted;
    pthread_mutex_unlock(&mutex);
    if (value && yields) {
        // Another process asked for the port: it is let go, and tried again
        // once that one had the time to take it (its tries are 2 s apart at most).
        uint64_t now = 0;
        (void)nbt_monotonic_ms(&now);
        if (usb::Ownership::takeWanted()) {
            if (now >= yieldUntil) {
                nbt_logf("USB phone access: the port is asked for; letting it go");
            }
            yieldUntil = now + 5000;
        }
        value = now >= yieldUntil;
    }
    return value;
}
void PhoneUsb::State::lost() {
    pthread_mutex_lock(&mutex);
    pending.reset();
    disconnected = true;
    pthread_mutex_unlock(&mutex);
}
PhoneUsb::PhoneUsb() {
}
PhoneUsb::~PhoneUsb() {
    if (state_) {
        pthread_mutex_lock(&state_->mutex);
        state_->wanted = false;
        state_->quit = true;
        state_->pending.reset();
        pthread_mutex_unlock(&state_->mutex);
        state_->signal();
        state_.reset(); // the worker retains ownership until cleanup finishes
    }
}
bool PhoneUsb::start(const char *id, bool yields) {
    if (!id || strlen(id) != 32) {
        return false;
    }
    if (state_) {
        if (strcmp(state_->carId, id)) {
            return false;
        }
        pthread_mutex_lock(&state_->mutex);
        state_->wanted = true;
        pthread_mutex_unlock(&state_->mutex);
        state_->signal();
        return true;
    }
    std::shared_ptr<State> state(new (std::nothrow) State(id));
    if (!state || !state->initialize()) {
        return false;
    }
    state->yields = yields;
    std::unique_ptr<std::shared_ptr<State>> task(new (std::nothrow) std::shared_ptr<State>(state));
    if (!task) {
        return false;
    }
    pthread_t thread;
    pthread_attr_t attributes;
    if (pthread_attr_init(&attributes)) {
        return false;
    }
    const bool configured = !pthread_attr_setdetachstate(&attributes, PTHREAD_CREATE_DETACHED);
    const bool started =
        configured && !pthread_create(&thread, &attributes, &PhoneUsb::main, task.get());
    pthread_attr_destroy(&attributes);
    if (!started) {
        return false;
    }
    (void)task.release();
    state_ = state;
    return true;
}
void PhoneUsb::stop() {
    if (!state_) {
        return;
    }
    pthread_mutex_lock(&state_->mutex);
    state_->wanted = false;
    state_->pending.reset();
    state_->disconnected = true;
    pthread_mutex_unlock(&state_->mutex);
    state_->signal();
}
core::UniqueFd PhoneUsb::takeStream() {
    if (!state_) {
        return core::UniqueFd();
    }
    pthread_mutex_lock(&state_->mutex);
    core::UniqueFd fd(std::move(state_->pending));
    pthread_mutex_unlock(&state_->mutex);
    return fd;
}
bool PhoneUsb::takeLost() {
    if (!state_) {
        return false;
    }
    pthread_mutex_lock(&state_->mutex);
    const bool value = state_->disconnected;
    state_->disconnected = false;
    pthread_mutex_unlock(&state_->mutex);
    return value;
}
void PhoneUsb::allowApple(bool allow) {
    if (!state_) {
        return;
    }
    pthread_mutex_lock(&state_->mutex);
    const bool changed = state_->appleAllowed != allow;
    state_->appleAllowed = allow;
    pthread_mutex_unlock(&state_->mutex);
    if (changed) {
        state_->signal();
    }
}
bool PhoneUsb::apple() {
    if (!state_) {
        return false;
    }
    pthread_mutex_lock(&state_->mutex);
    const bool value = state_->appleLinked;
    pthread_mutex_unlock(&state_->mutex);
    return value;
}
void *PhoneUsb::main(void *opaque) {
    std::unique_ptr<std::shared_ptr<State>> task(static_cast<std::shared_ptr<State> *>(opaque));
    (*task)->run();
    return NULL;
}
} // namespace worker
} // namespace nbt
