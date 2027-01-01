// SPDX-License-Identifier: MPL-2.0
/* WalControl info writes a whole table to the car's log. Use the server's own notices
 * to invalidate it instead of dumping that table on every placement check. A notice
 * can only request a fresh check, never authorize showing a window. WalServer logs
 * each change it makes ("visibility changed 1052=VIDEO: 0 => 1", "zorder changed 256:
 * 5 => 2", "NEW WINDOW DATA: 1052@...", "Window 1052 == 0x41c destroyed."). */
#include "wal_layer.hpp"

#if NBT_WAL_DISPLAY
#include <stdlib.h>
#include <string.h>

namespace nbt {
namespace display {
namespace wal {
namespace {

// One reader in the GUI, another in the application host's gamepad watcher.
// Only those processes' respective display owner calls this interface.
Slog events;

struct Notices {
    unsigned watched;
    int level; // the highest seen: 0, 1 (check again) or 2 (may cover: hide first)
};

bool video(unsigned long id) {
    return id == kEarlyVideo || id == kVideo || id == kVideoRear || id == kAssist;
}

// The level of one notice: a video window being shown may put it behind ours; any other
// change to a window that matters only calls for a fresh table.
int level(const char *line, unsigned watched) {
    if (!line) {
        return 2; // a record not read whole
    }
    const char *event = strstr(line, "[wal::WalServerInterface::processEventChanged:");
    const char *id = NULL, *key = NULL;
    if (event) {
        const char *keys[] = {"visibility changed ", "zorder changed ", "NEW WINDOW DATA: "};
        for (unsigned i = 0; i < 3 && !id; ++i) {
            const char *at = strstr(event, keys[i]);
            key = keys[i];
            id = at ? at + strlen(keys[i]) : NULL;
        }
        if (!id) {
            return strstr(event, "wake up") ? 2 : 0;
        }
    } else {
        const char *prefix = "[wal::WalServer] Window ";
        const char *window = strstr(line, prefix);
        if (!window || !strstr(window, "destroyed.")) {
            return 0;
        }
        id = window + strlen(prefix);
    }
    char *end = NULL;
    const unsigned long value = strtoul(id, &end, 10);
    if (end == id) {
        return 2;
    }
    if (!video(value) && value != kHmi && !(watched && value == watched)) {
        return 0;
    }
    if (video(value) && key && !strcmp(key, "visibility changed ")) {
        const char *to = strstr(end, "=> ");
        return !to || strtol(to + 3, NULL, 10) != 0 ? 2 : 1;
    }
    return 1;
}

void notice(void *context, const char *line) {
    Notices &n = *static_cast<Notices *>(context);
    const int seen = level(line, n.watched);
    n.level = seen > n.level ? seen : n.level;
}

} // namespace

void closeEvents() {
    events.close();
}

int eventsChanged(unsigned watched) {
    const bool fresh = !events.isOpen;
    if (fresh && !events.open()) {
        return -1;
    }
    // A new reader first goes through the log's history: nothing in it is news, but nothing is
    // known since the last table either. Bound a busy log: what is left is read next time, and
    // the table read meanwhile sees the screen as it is.
    Notices n = {watched, 0};
    const int read = events.read(notice, &n, fresh ? 1024u : 64u);
    if (read < 0) {
        return -1;
    }
    return fresh ? 1 : (read || n.level > 1 ? n.level : 1);
}

} // namespace wal
} // namespace display
} // namespace nbt
#endif
