// SPDX-License-Identifier: MPL-2.0
/* The car's system log read directly (wal_layer.hpp's Slog): /dev/slog, opened non-blocking,
 * gives every event logged since the last read and then EAGAIN; the first reads give the log's
 * history (QNX 6.5 SP1 VM, slogger: a blocking read waits for the next event). An event is
 * sys/slog.h's: three header words (the count of data words in bits 16-23, text in bit 3),
 * then its data, a slogf()'s text ending in a NUL. */
#include "wal_layer.hpp"

#if NBT_WAL_DISPLAY

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

namespace nbt {
namespace display {
namespace wal {
namespace {

const size_t kHeader = 3;

size_t dataWords(uint32_t first) {
    return (first >> 16) & 0xffu;
}

bool textEvent(uint32_t first) {
    return (first & 8u) != 0;
}

} // namespace

bool Slog::open() {
    close();
    const char *path = "/dev/slog";
#ifdef NBT_TESTING
    path = getenv("NBT_TEST_WAL_EVENTS"); // a file of such events, which the test appends to
    if (!path) {
        errno = ENOENT;
        return false;
    }
#endif
    fd = ::open(path, O_RDONLY | O_NONBLOCK);
    if (fd < 0 || fcntl(fd, F_SETFD, FD_CLOEXEC)) {
        close();
        return false;
    }
    isOpen = true;
    used = 0;
    return true;
}

void Slog::close() {
    if (isOpen && fd >= 0) {
        (void)::close(fd);
    }
    isOpen = false;
    fd = -1;
    used = 0;
}

// Whole events from the front of the buffer, to sink; what an event cut short leaves moves to
// the front for the next read.
void Slog::deliver(Sink sink, void *context) {
    const size_t total = used / sizeof(uint32_t);
    size_t at = 0;
    while (total - at >= kHeader && kHeader + dataWords(words[at]) <= total - at) {
        const size_t count = dataWords(words[at]);
        if (textEvent(words[at])) {
            char *text = reinterpret_cast<char *>(words + at + kHeader);
            const size_t bytes = count * sizeof(uint32_t);
            sink(context, bytes && memchr(text, 0, bytes) ? text : NULL);
        }
        at += kHeader + count;
    }
    const size_t left = used - at * sizeof(uint32_t);
    memmove(words, words + at, left);
    used = left;
}

int Slog::read(Sink sink, void *context, unsigned reads) {
    if (!isOpen) {
        return -1;
    }
    for (unsigned i = 0; i < reads; ++i) {
        const ssize_t n = ::read(fd, reinterpret_cast<char *>(words) + used, sizeof(words) - used);
        if (n > 0) {
            used += static_cast<size_t>(n);
            deliver(sink, context);
            if (used == sizeof(words)) { // no whole event fits: not the log's format
                sink(context, NULL);
                used = 0;
            }
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            return 1;
#ifdef NBT_TESTING
        } else if (!n) {
            return 1; // the test's file: its end
#endif
        } else {
            close();
            return -1;
        }
    }
    return 0;
}

} // namespace wal
} // namespace display
} // namespace nbt

#endif // NBT_WAL_DISPLAY
