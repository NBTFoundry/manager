// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/file_work.hpp"

#include "nbt/core/mutex.hpp"
#include "nbt/core/system.hpp"
#include "nbt/log.h"

#include <errno.h>
#include <fcntl.h>
#include <new>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdlib.h>
#include <type_traits>
#include <unistd.h>
#include <vector>

namespace nbt {
namespace gui {
namespace {

const uint64_t kBudgetWindowMs = 1000;
const unsigned kBudgetMs = 200;
#ifdef NBT_TESTING
unsigned testBudgetMs = 0;
#endif

unsigned budget() {
#ifdef NBT_TESTING
    // A busy machine is no slow disk; a test of one says so (NBT_TEST_SLOW_FILES_MS).
    if (testBudgetMs || !getenv("NBT_TEST_SLOW_FILES_MS")) {
        return testBudgetMs ? testBudgetMs : 20000;
    }
#endif
    return kBudgetMs;
}

uint64_t nowOr(uint64_t fallback) {
    const core::Result<uint64_t> now = core::monotonicMs();
    return now.get() ? now.value() : fallback;
}

} // namespace

/* Made once and never freed: its thread may be inside a read when the process ends. */
class FileWork {
public:
    static FileWork &get(bool apart = false) {
        static std::aligned_storage<sizeof(FileWork), alignof(FileWork)>::type storage[2];
        static FileWork *const work = new (&storage[0]) FileWork(false);
        static FileWork *const other = new (&storage[1]) FileWork(true);
        return apart ? *other : *work;
    }
    static FileWork &of(const FileJobRef &job) {
        return get(job && job->apart_);
    }

    void post(const FileJobRef &job) {
        if (!job) {
            return;
        }
        job->done_ = false;
        if (!start()) {
            job->run();
            job->done_ = true;
            return;
        }
        ++outstanding_;
        pthread_mutex_lock(&mutex_);
        queue_.push_back(job);
        pthread_cond_signal(&posted_);
        pthread_mutex_unlock(&mutex_);
    }

    bool done(const FileJobRef &job) {
        collect();
        return job && job->done_;
    }

    bool wait(const FileJobRef &job) {
        if (done(job) || !job) {
            return job != NULL;
        }
        uint64_t now = nowOr(windowMs_);
        if (now < windowMs_ || now - windowMs_ >= kBudgetWindowMs) {
            windowMs_ = now;
            waitedMs_ = 0;
        }
        const unsigned budgetMs = budget();
        while (!job->done_ && waitedMs_ < budgetMs) {
            sleepFor(static_cast<unsigned>(budgetMs - waitedMs_));
            const uint64_t after = nowOr(now);
            waitedMs_ += after > now ? after - now : 0;
            now = after;
            collect();
        }
        return job->done_;
    }

    bool finish(unsigned ms) {
        const uint64_t from = nowOr(0);
        uint64_t now = from;
        collect();
        while (outstanding_ && now >= from && now - from < ms) {
            sleepFor(static_cast<unsigned>(ms - (now - from)));
            now = nowOr(from + ms);
            collect();
        }
        return !outstanding_;
    }

private:
    explicit FileWork(bool apart) : apart_(apart) {
        (void)apart_; // read by test builds only
        pthread_mutex_init(&mutex_, NULL);
        pthread_cond_init(&posted_, NULL);
    }

    bool start() {
        if (started_ || failed_) {
            return started_;
        }
        failed_ = pipe(wake_) != 0;
        for (int i = 0; !failed_ && i < 2; ++i) {
            failed_ = fcntl(wake_[i], F_SETFL, O_NONBLOCK) || fcntl(wake_[i], F_SETFD, FD_CLOEXEC);
        }
        // Signals stay with the UI thread, which handles them.
        sigset_t all, previous;
        sigfillset(&all);
        if (!failed_ && !pthread_sigmask(SIG_BLOCK, &all, &previous)) {
            pthread_t thread;
            failed_ = pthread_create(&thread, NULL, loop, this) != 0;
            started_ = !failed_;
            if (started_) {
                pthread_detach(thread); // never joined: it may be inside a read for long
            }
            (void)pthread_sigmask(SIG_SETMASK, &previous, NULL);
        }
        if (!started_) {
            failed_ = true;
            nbt_logf("no thread for the menu's files (errno %d); read in its own", errno);
        }
        return started_;
    }

    static void *loop(void *self) {
        static_cast<FileWork *>(self)->work();
        return NULL;
    }

    void work() {
        for (;;) {
            pthread_mutex_lock(&mutex_);
            while (queue_.empty()) {
                pthread_cond_wait(&posted_, &mutex_);
            }
            FileJobRef job = queue_.front();
            queue_.erase(queue_.begin());
            pthread_mutex_unlock(&mutex_);
#ifdef NBT_TESTING
            const char *slow = getenv("NBT_TEST_SLOW_FILES_MS");
            if (slow && !apart_) {
                usleep(static_cast<useconds_t>(atoi(slow)) * 1000u);
            }
#endif
            job->run();
            pthread_mutex_lock(&mutex_);
            finished_.push_back(FileJobRef());
            finished_.back().swap(job); // the last reference is never this thread's
            pthread_mutex_unlock(&mutex_);
            (void)!write(wake_[1], "w", 1);
        }
    }

    void collect() {
        if (!outstanding_) {
            return;
        }
        char bytes[64];
        while (read(wake_[0], bytes, sizeof(bytes)) > 0) {
        }
        std::vector<FileJobRef> ready;
        pthread_mutex_lock(&mutex_);
        ready.swap(finished_);
        pthread_mutex_unlock(&mutex_);
        for (size_t i = 0; i < ready.size(); ++i) {
            ready[i]->done_ = true;
            --outstanding_;
        }
    }

    void sleepFor(unsigned ms) {
        struct pollfd ready = {wake_[0], POLLIN, 0};
        (void)poll(&ready, 1, static_cast<int>(ms ? ms : 1));
    }

    const bool apart_;
    pthread_mutex_t mutex_;
    pthread_cond_t posted_;
    std::vector<FileJobRef> queue_, finished_; // under mutex_
    // The UI thread's.
    int wake_[2] = {-1, -1};
    bool started_ = false, failed_ = false;
    size_t outstanding_ = 0;
    uint64_t windowMs_ = 0, waitedMs_ = 0;
};

void filePost(const FileJobRef &job) {
    FileWork::get().post(job);
}

void filePostApart(const FileJobRef &job) {
    if (job) {
        job->apart_ = true;
        FileWork::get(true).post(job);
    }
}

bool fileDone(const FileJobRef &job) {
    return FileWork::of(job).done(job);
}

bool fileWait(const FileJobRef &job) {
    return FileWork::of(job).wait(job);
}

bool fileFinish(unsigned ms) {
    const bool first = FileWork::get(true).finish(ms / 4);
    return FileWork::get().finish(ms) && first;
}

#ifdef NBT_TESTING
void fileWaitBudget(unsigned ms) {
    testBudgetMs = ms;
}
#endif

} // namespace gui
} // namespace nbt
