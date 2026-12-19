// SPDX-License-Identifier: MPL-2.0
#include "nbt/log/file_syncer.hpp"

#include <errno.h>
#include <signal.h>
#include <unistd.h>

namespace nbt {
namespace log {

FileSyncer::FileSyncer()
    : lock_(), wake_(), done_(), thread_(), started_(false), failed_(false), stopping_(false),
      busy_(false), queue_(), count_(0), error_(0) {
    pthread_mutex_init(&lock_, NULL);
    pthread_cond_init(&wake_, NULL);
    pthread_cond_init(&done_, NULL);
}

FileSyncer::~FileSyncer() {
    if (started_) {
        pthread_mutex_lock(&lock_);
        stopping_ = true;
        pthread_cond_signal(&wake_);
        pthread_mutex_unlock(&lock_);
        pthread_join(thread_, NULL); // it syncs what is queued first
    }
    pthread_cond_destroy(&done_);
    pthread_cond_destroy(&wake_);
    pthread_mutex_destroy(&lock_);
}

bool FileSyncer::start() {
    if (started_ || failed_) {
        return started_;
    }
    // The host's signals stay with its loop.
    sigset_t all, previous;
    sigfillset(&all);
    pthread_sigmask(SIG_SETMASK, &all, &previous);
    started_ = pthread_create(&thread_, NULL, &FileSyncer::main, this) == 0;
    pthread_sigmask(SIG_SETMASK, &previous, NULL);
    failed_ = !started_;
    return started_;
}

bool FileSyncer::submit(int fd) {
    if (fd < 0 || !start()) {
        return false;
    }
    pthread_mutex_lock(&lock_);
    const bool taken = count_ < kQueue;
    if (taken) {
        queue_[count_++] = fd;
        pthread_cond_signal(&wake_);
    }
    pthread_mutex_unlock(&lock_);
    return taken;
}

bool FileSyncer::idle() {
    if (!started_) {
        return true;
    }
    pthread_mutex_lock(&lock_);
    const bool idle = !count_ && !busy_;
    pthread_mutex_unlock(&lock_);
    return idle;
}

void FileSyncer::drain() {
    if (!started_) {
        return;
    }
    pthread_mutex_lock(&lock_);
    while (count_ || busy_) {
        pthread_cond_wait(&done_, &lock_);
    }
    pthread_mutex_unlock(&lock_);
}

int FileSyncer::takeError() {
    if (!started_) {
        return 0;
    }
    pthread_mutex_lock(&lock_);
    const int error = error_;
    error_ = 0;
    pthread_mutex_unlock(&lock_);
    return error;
}

void *FileSyncer::main(void *self) {
    static_cast<FileSyncer *>(self)->run();
    return NULL;
}

void FileSyncer::run() {
    pthread_mutex_lock(&lock_);
    for (;;) {
        while (!count_ && !stopping_) {
            pthread_cond_wait(&wake_, &lock_);
        }
        if (!count_) {
            break; // stopping, and nothing left
        }
        const int fd = queue_[0];
        for (unsigned i = 1; i < count_; ++i) {
            queue_[i - 1] = queue_[i];
        }
        --count_;
        busy_ = true;
        pthread_mutex_unlock(&lock_);
        const int error = fsync(fd) ? (errno ? errno : EIO) : 0;
        close(fd);
        pthread_mutex_lock(&lock_);
        busy_ = false;
        if (error) {
            error_ = error;
        }
        if (!count_) {
            pthread_cond_broadcast(&done_);
        }
    }
    pthread_mutex_unlock(&lock_);
}

} // namespace log
} // namespace nbt
