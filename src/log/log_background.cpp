// SPDX-License-Identifier: MPL-2.0
/* The debug log of a process whose threads must not wait for the disk: the GUI, whose heartbeat
 * and controller stood still with a slow one while the log was on (simulator, 1 Jan 2027;
 * crash-intake #79). A thread writes the lines, in order. Who logs still waits for its line, so
 * that it is in the file before whatever comes next, but all of them together for at most 200 ms
 * of each second; then they go on. */
#include "nbt/log.h"
#include "nbt/log/internal.hpp"

#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

namespace {

const unsigned kLines = 64;
const uint64_t kWindowMs = 1000, kBudgetMs = 200;

struct Line {
    char text[NBT_LOG_LINE + 64];
    size_t length;
};

pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t posted = PTHREAD_COND_INITIALIZER, written;
Line lines[kLines]; // under `mutex`, as all below
unsigned head, count, lost;
unsigned long long postedLines, writtenLines;
uint64_t windowMs, waitedMs;
bool running;

uint64_t nowMs() {
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now)) {
        return 0;
    }
    return static_cast<uint64_t>(now.tv_sec) * 1000u +
           static_cast<uint64_t>(now.tv_nsec) / 1000000u;
}

// Until line `number` is written, or `untilMs`. With `mutex` held.
void waitFor(unsigned long long number, uint64_t untilMs) {
    struct timespec until;
    until.tv_sec = static_cast<time_t>(untilMs / 1000u);
    until.tv_nsec = static_cast<long>(untilMs % 1000u) * 1000000L;
    while (writtenLines < number && nowMs() < untilMs) {
        (void)pthread_cond_timedwait(&written, &mutex, &until);
    }
}

void handOver(const char *text, size_t length) {
    pthread_mutex_lock(&mutex);
    if (count == kLines || length > sizeof(lines[0].text)) {
        ++lost;
        pthread_mutex_unlock(&mutex);
        return;
    }
    Line &line = lines[(head + count) % kLines];
    memcpy(line.text, text, length);
    line.length = length;
    ++count;
    const unsigned long long number = ++postedLines;
    pthread_cond_signal(&posted);
    const uint64_t from = nowMs();
    if (from < windowMs || from - windowMs >= kWindowMs) {
        windowMs = from;
        waitedMs = 0;
    }
    if (waitedMs < kBudgetMs) {
        waitFor(number, from + kBudgetMs - waitedMs);
        const uint64_t now = nowMs();
        waitedMs += now > from ? now - from : 0;
    }
    pthread_mutex_unlock(&mutex);
}

void *writer(void *) {
    pthread_mutex_lock(&mutex);
    for (;;) {
        while (!count) {
            pthread_cond_wait(&posted, &mutex);
        }
        const Line line = lines[head];
        const unsigned missing = count == 1 ? lost : 0; // they came after what was waiting
        lost -= missing;
        pthread_mutex_unlock(&mutex);
#ifdef NBT_TESTING
        const char *slow = getenv("NBT_TEST_SLOW_LOG_MS");
        if (slow) {
            usleep(static_cast<useconds_t>(atoi(slow)) * 1000u);
        }
#endif
        nbt_log_write(line.text, line.length);
        if (missing) {
            char text[96];
            const int n =
                nbt_log_line(text, sizeof(text), "%u line(s) not logged: slow disk", missing);
            if (n > 0) {
                nbt_log_write(text, static_cast<size_t>(n));
            }
        }
        pthread_mutex_lock(&mutex);
        head = (head + 1) % kLines;
        --count;
        ++writtenLines;
        pthread_cond_broadcast(&written);
    }
    return NULL;
}

} // namespace

void nbt_log_background(void) {
    if (running) {
        return;
    }
    pthread_condattr_t monotonic;
    int error = pthread_condattr_init(&monotonic);
    if (!error) {
        error = pthread_condattr_setclock(&monotonic, CLOCK_MONOTONIC);
        error = error ? error : pthread_cond_init(&written, &monotonic);
        (void)pthread_condattr_destroy(&monotonic);
    }
    // Signals stay with the threads that handle them.
    sigset_t all, previous;
    sigfillset(&all);
    error = error ? error : pthread_sigmask(SIG_BLOCK, &all, &previous);
    if (!error) {
        pthread_t thread;
        error = pthread_create(&thread, NULL, writer, NULL);
        (void)pthread_sigmask(SIG_SETMASK, &previous, NULL);
        running = !error;
        if (running) {
            (void)pthread_detach(thread); // never joined: it may be inside a write for long
            nbt_log_set_writer(handOver);
            return;
        }
    }
    nbt_logf("no thread for the log (error %d); a slow disk holds up who logs", error);
}

int nbt_log_flush(unsigned ms) {
    if (!running) {
        return 0;
    }
    pthread_mutex_lock(&mutex);
    waitFor(postedLines, nowMs() + ms);
    const bool all = writtenLines == postedLines;
    pthread_mutex_unlock(&mutex);
    return all ? 0 : -1;
}

void nbt_log_end(unsigned ms) {
    if (!nbt_log_flush(ms)) {
        nbt_log_close();
    }
}
