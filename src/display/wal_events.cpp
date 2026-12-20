// SPDX-License-Identifier: MPL-2.0
/* WalControl info writes a whole table to the car's log. Use the server's own notices
 * to invalidate it instead of dumping that table on every placement check. A notice
 * can only request a fresh check, never authorize showing a window. */
#include "wal_layer.hpp"

#if NBT_WAL_DISPLAY
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#ifdef __QNX__
#include <sys/slog.h>
#endif

namespace nbt {
namespace display {
namespace wal {
namespace {

// One reader in the GUI, another in the application host's gamepad watcher.
// Only those processes' respective display owner calls this interface.
int events = -1;
uint32_t records[4096];

bool relevant(const char *line, unsigned watched) {
    const char *event = strstr(line, "[wal::WalServerInterface::processEventChanged:");
    const char *id = NULL;
    if (event) {
        const char *keys[] = {"visibility changed ", "zorder changed ", "NEW WINDOW DATA: "};
        for (unsigned i = 0; i < 3; ++i) {
            const char *key = strstr(event, keys[i]);
            if (key) {
                id = key + strlen(keys[i]);
                break;
            }
        }
        if (!id && strstr(event, "wake up")) {
            return true;
        }
    } else {
        const char *key = "[wal::WalServer] Window ";
        const char *window = strstr(line, key);
        if (window && strstr(window, "destroyed.")) {
            id = window + strlen(key);
        }
    }
    if (!id) {
        return false;
    }
    char *end = NULL;
    const unsigned long value = strtoul(id, &end, 10);
    return end == id || value == kHmi || value == kEarlyVideo || value == kVideo ||
           value == kVideoRear || (watched && value == watched);
}

bool changed(size_t bytes, unsigned watched) {
    if (bytes % sizeof(uint32_t)) {
        return true;
    }
    const size_t words = bytes / sizeof(uint32_t);
    for (size_t pos = 0; pos < words;) {
        const uint32_t first = records[pos];
#ifdef __QNX__
        const size_t header = _SLOG_HDRINTS, count = _SLOG_GETCOUNT(first);
        const bool text = _SLOG_GETTEXT(first) != 0;
#else
        // QNX 6.5 records in the host tests.
        const size_t header = 3, count = (first >> 16) & 255;
        const bool text = (first & 8) != 0;
#endif
        if (header + count > words - pos) {
            return true;
        }
        if (text) {
            const char *line = reinterpret_cast<const char *>(records + pos + header);
            if (!memchr(line, 0, count * sizeof(uint32_t)) || relevant(line, watched)) {
                return true;
            }
        }
        pos += header + count;
    }
    return false;
}

} // namespace

void closeEvents() {
    if (events >= 0) {
        close(events);
        events = -1;
    }
}

int eventsChanged(unsigned watched) {
    bool dirty = events < 0;
    if (dirty) {
        const char *path = "/dev/slog";
#ifdef NBT_TESTING
        path = getenv("NBT_TEST_WAL_EVENTS");
        if (!path) {
            return -1;
        }
#endif
        events = open(path, O_RDONLY | O_NONBLOCK);
        if (events < 0 || fcntl(events, F_SETFD, FD_CLOEXEC)) {
            closeEvents();
            return -1;
        }
    }
    // Bound a busy log. A gap, a short record or a lost reader invalidates the snapshot.
    for (unsigned i = 0; i < 64; ++i) {
        const ssize_t n = read(events, records, sizeof(records));
        if (n > 0) {
            dirty = dirty || changed(static_cast<size_t>(n), watched);
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            return dirty;
#ifdef NBT_TESTING
        } else if (!n) {
            return dirty; // regular file to which the test appends events
#endif
        } else {
            closeEvents();
            return -1;
        }
    }
    return -1;
}

} // namespace wal
} // namespace display
} // namespace nbt
#endif
