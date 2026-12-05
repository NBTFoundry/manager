// SPDX-License-Identifier: MPL-2.0
#include "nbt/worker/phone_usb.hpp"
#include <fcntl.h>
#include <string.h>
#include <sys/select.h>
#include <unistd.h>
#include <utility>
namespace nbt {
namespace worker {
PhoneUsb::PhoneUsb() : mutex_(), thread_(), running_(false), stop_(false), lost_(false), carId_() {
    pthread_mutex_init(&mutex_, NULL);
}
PhoneUsb::~PhoneUsb() {
    stop();
    pthread_mutex_destroy(&mutex_);
}
bool PhoneUsb::start(const char *id) {
    if (running_) {
        return true;
    }
    if (!id || strlen(id) != 32 || !ownership_.acquire()) {
        return false;
    }
    memcpy(carId_, id, 33);
    int wake[2];
    if (pipe(wake)) {
        ownership_.release();
        return false;
    }
    wakeRead_.reset(wake[0]);
    wakeWrite_.reset(wake[1]);
    if (wake[0] >= FD_SETSIZE || fcntl(wake[0], F_SETFL, O_NONBLOCK) ||
        fcntl(wake[1], F_SETFL, O_NONBLOCK) || fcntl(wake[0], F_SETFD, FD_CLOEXEC) ||
        fcntl(wake[1], F_SETFD, FD_CLOEXEC)) {
        stop();
        return false;
    }
    if (!port_.start("manager", wakeWrite_.get(), true)) {
        stop();
        return false;
    }
    stop_ = lost_ = false;
    if (pthread_create(&thread_, NULL, &PhoneUsb::main, this)) {
        stop();
        return false;
    }
    running_ = true;
    return true;
}
void PhoneUsb::stop() {
    pthread_mutex_lock(&mutex_);
    stop_ = true;
    pthread_mutex_unlock(&mutex_);
    if (wakeWrite_.valid()) {
        const char byte = 0;
        (void)!write(wakeWrite_.get(), &byte, 1);
    }
    if (running_) {
        pthread_join(thread_, NULL);
        running_ = false;
    }
    port_.stop();
    pending_.reset();
    wakeRead_.reset();
    wakeWrite_.reset();
    ownership_.release();
}
bool PhoneUsb::stopping() {
    pthread_mutex_lock(&mutex_);
    const bool value = stop_;
    pthread_mutex_unlock(&mutex_);
    return value;
}
core::UniqueFd PhoneUsb::takeStream() {
    pthread_mutex_lock(&mutex_);
    core::UniqueFd fd(std::move(pending_));
    pthread_mutex_unlock(&mutex_);
    return fd;
}
bool PhoneUsb::takeLost() {
    pthread_mutex_lock(&mutex_);
    const bool lost = lost_;
    lost_ = false;
    pthread_mutex_unlock(&mutex_);
    return lost;
}
void *PhoneUsb::main(void *self) {
    static_cast<PhoneUsb *>(self)->run();
    return NULL;
}
} // namespace worker
} // namespace nbt
