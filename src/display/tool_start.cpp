// SPDX-License-Identifier: MPL-2.0
/* The start of a layer tool on a thread of its own (layer_tool.hpp). spawn() reads the program from
 * the disk and cannot be given up: on the caller's thread a busy disk held the menu in it, with no
 * heartbeat, until the launcher ended it (crash-intake #61, stage run.panel). */
#include "layer_tool.hpp"

#include "nbt/core/mutex.hpp"
#include "nbt/core/system.hpp"
#include "nbt/process/child_spawn.hpp"

#include <errno.h>
#include <new>
#include <pthread.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>

namespace nbt {
namespace display {
namespace layer_tool {
namespace {

// Starts given up that have not returned yet: no further one until one of them does.
const unsigned kLateMax = 2;
core::StaticMutex lateLock = NBT_STATIC_MUTEX_INITIALIZER;
unsigned late = 0;

} // namespace

bool startsLate() {
    core::LockGuard guard(lateLock);
    return late >= kLateMax;
}

ToolStart::ToolStart()
    : pid_(0), error_(0), startedMs_(0), started_(false), abandoned_(false), count_(0) {
    pthread_mutex_init(&mutex_, NULL);
}

ToolStart::~ToolStart() {
    pthread_mutex_destroy(&mutex_);
}

bool ToolStart::take(char *const argv[], char *const env[], core::UniqueFd &null,
                     core::UniqueFd &writer) {
    for (count_ = 0; argv[count_]; ++count_) {
        if (count_ >= kArgumentsMax) {
            return false;
        }
        argv_[count_] = strdup(argv[count_]);
        args_[count_].reset(argv_[count_]);
        if (!argv_[count_]) {
            return false;
        }
    }
    argv_[count_] = NULL;
    size_t size = 0;
    while (env[size]) {
        ++size;
    }
    env_.reset(new (std::nothrow) char *[size + 1]);
    if (!env_) {
        return false;
    }
    // LayerManagerControl does not use EGL/GLESv2/KD; omit LD_PRELOAD so it
    // does not initialize the HMI graphics stack on every poll.
    size_t out = 0;
    for (size_t i = 0; i < size; ++i) {
        if (strncmp(env[i], "LD_PRELOAD=", 11)) {
            env_[out++] = env[i];
        }
    }
    env_[out] = NULL;
    null_.reset(null.release());
    writer_.reset(writer.release());
    return true;
}

void ToolStart::spawn() {
    const int fds[3] = {null_.get(), writer_.get(), writer_.get()};
    pid_t pid = 0;
    const int error = process::spawnChild(argv_[0], argv_, env_.get(), fds, 3, &pid);
    const core::Result<uint64_t> now = core::monotonicMs();
    pthread_mutex_lock(&mutex_);
    startedMs_ = now.get() ? now.value() : 0;
    pid_ = error ? 0 : pid;
    error_ = error;
    started_ = true;
    const bool abandoned = abandoned_;
    null_.reset();
    writer_.reset(); // after pid_: the caller reads it once the output has ended
    pthread_mutex_unlock(&mutex_);
    if (!abandoned) {
        return;
    }
    if (!error) {
        (void)kill(pid, SIGKILL);
        int status = 0;
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
        }
    }
    core::LockGuard guard(lateLock);
    --late;
}

void *ToolStart::main(void *context) {
    const std::unique_ptr<std::shared_ptr<ToolStart>> self(
        static_cast<std::shared_ptr<ToolStart> *>(context));
    (*self)->spawn();
    return NULL;
}

void ToolStart::begin(const std::shared_ptr<ToolStart> &start) {
    std::unique_ptr<std::shared_ptr<ToolStart>> own(new (std::nothrow)
                                                        std::shared_ptr<ToolStart>(start));
    sigset_t all, previous;
    sigfillset(&all);
    // Signals stay with the thread that handles them.
    if (own && !pthread_sigmask(SIG_BLOCK, &all, &previous)) {
        pthread_t thread;
        const int error = pthread_create(&thread, NULL, main, own.get());
        if (!error) {
            (void)own.release(); // the thread's now
            pthread_detach(thread);
        }
        (void)pthread_sigmask(SIG_SETMASK, &previous, NULL);
        if (!error) {
            return;
        }
    }
    start->spawn(); // no thread: here
}

bool ToolStart::result(pid_t *pid, int *error, uint64_t *startedMs) {
    pthread_mutex_lock(&mutex_);
    const bool started = started_;
    if (!started) {
        abandoned_ = true;
        core::LockGuard guard(lateLock);
        ++late;
    }
    *pid = pid_;
    *error = error_;
    *startedMs = startedMs_;
    pthread_mutex_unlock(&mutex_);
    return started;
}

} // namespace layer_tool
} // namespace display
} // namespace nbt
