// SPDX-License-Identifier: MPL-2.0
/* WalServer's window table (wal_layer.hpp): `WalControl info` writes it only to the system log,
 * a block per window ("[wal] Window id: 1052", "[wal] Z-Order: 3", "[wal] Is visible: yes"),
 * after the start line its library writes ("[wal::libwal] version = ..., pid = <pid>"). The
 * log is read directly (Slog): its history first, left aside, then what WalControl wrote, which
 * is all there once it has ended; of that, only the lines after its own start line count. */
#include "wal_layer.hpp"

#if NBT_WAL_DISPLAY

#include "layer_tool.hpp"
#include "nbt/log.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace nbt {
namespace display {
namespace wal {
namespace {

// Reads of the log at most: its history (a few hundred KB on a car), then WalControl's dump.
const unsigned kHistoryReads = 4096, kDumpReads = 256;

struct Reader {
    Table *table;
    long pid; // WalControl's: its start line opens the block that counts
    bool invalid, haveZ, haveVisibility;
    bool counting; // after that line
    char line[256];
};

const char *after(const char *line, const char *key) {
    const char *at = strstr(line, key);
    return at ? at + strlen(key) : NULL;
}

bool number(const char *value, long &out) {
    char *end = NULL;
    errno = 0;
    out = strtol(value, &end, 0);
    return end != value && !errno && out >= 0 && out <= 0x7fffffffL &&
           end[strspn(end, " \t\r")] == 0;
}

bool visibility(const char *value, bool &visible) {
    while (*value == ' ') {
        ++value;
    }
    visible = !strcmp(value, "yes") || !strcmp(value, "true") || !strcmp(value, "1") ||
              !strcmp(value, "on");
    return visible || !strcmp(value, "no") || !strcmp(value, "false") || !strcmp(value, "0") ||
           !strcmp(value, "off");
}

void parseLine(Reader &r) {
    const char *value = after(r.line, "[wal::libwal] version");
    if (value) { // a WalControl's (or any client's) start: ours opens what counts
        const char *pid = after(value, "pid = ");
        const bool ours = pid && strtol(pid, NULL, 10) == r.pid;
        if (ours) {
            r.table->count = 0;
            r.invalid = r.haveVisibility = r.haveZ = false;
        }
        r.counting = ours || (r.counting && !pid);
        return;
    }
    if (!r.counting) {
        return;
    }
    Table &t = *r.table;
    Window *last = t.count ? &t.windows[t.count - 1] : NULL;
    if ((value = after(r.line, "[wal] Window id:")) != NULL) {
        long id;
        if ((last && (!r.haveZ || !r.haveVisibility)) ||
            t.count >= static_cast<int>(sizeof(t.windows) / sizeof(t.windows[0])) ||
            !number(value, id) || t.find(static_cast<unsigned>(id))) {
            r.invalid = true;
            return;
        }
        Window &w = t.windows[t.count++];
        w.id = static_cast<unsigned>(id);
        w.z = -1;
        w.visible = false;
        r.haveZ = r.haveVisibility = false;
    } else if (last && (value = after(r.line, "[wal] Z-Order:")) != NULL) {
        r.invalid = r.invalid || r.haveZ || !number(value, last->z);
        r.haveZ = true;
    } else if (last && (value = after(r.line, "[wal] Is visible:")) != NULL) {
        r.invalid = r.invalid || r.haveVisibility || !visibility(value, last->visible);
        r.haveVisibility = true;
    }
}

void skip(void *, const char *) {
}

// One event, one line; a record not read whole inside the dump spoils it.
void line(void *context, const char *text) {
    Reader &r = *static_cast<Reader *>(context);
    if (!text) {
        r.invalid = r.invalid || r.counting;
        return;
    }
    size_t used = strlen(text);
    used = used < sizeof(r.line) ? used : sizeof(r.line) - 1;
    memcpy(r.line, text, used);
    while (used &&
           (r.line[used - 1] == '\r' || r.line[used - 1] == '\n' || r.line[used - 1] == ' ')) {
        --used;
    }
    r.line[used] = 0;
    parseLine(r);
}

const char *controlPath() {
#ifdef NBT_TESTING
    const char *path = getenv("NBT_TEST_WAL_CONTROL");
    if (path) {
        return path;
    }
#endif
    return "/opt/sys/bin/WalControl";
}

} // namespace

const Window *Table::find(unsigned id) const {
    for (int i = 0; i < count; ++i) {
        if (windows[i].id == id) {
            return &windows[i];
        }
    }
    return NULL;
}

int control(const char *a, const char *b, const char *c) {
    const char *const args[] = {a, b, c, NULL};
    char output[128];
    return layer_tool::runTool(controlPath(), args, output, sizeof(output), NULL);
}

bool readTable(Table &table, char *why, size_t size) {
    table.count = 0;
    // Not on the stack: the application host asks from a thread with the default one. One caller
    // per process (wal_events.cpp), opened and closed at each read.
    static Slog log;
    if (!log.open() || log.read(skip, NULL, kHistoryReads) != 1) {
        snprintf(why, size, "the system log could not be read (errno %d)", errno);
        log.close();
        return false;
    }
    const char *const args[] = {"info", NULL};
    char output[128];
    pid_t walControl = 0;
    if (layer_tool::runTool(controlPath(), args, output, sizeof(output), &walControl) != 0) {
        snprintf(why, size, "WalControl info failed (errno %d)", errno);
        log.close();
        return false;
    }
    Reader r;
    memset(&r, 0, sizeof(r));
    r.table = &table;
    r.pid = static_cast<long>(walControl);
    const int read = log.read(line, &r, kDumpReads);
    const int error = errno;
    log.close();
    if (read != 1) {
        snprintf(why, size, "the system log could not be read after WalControl (errno %d)", error);
        return false;
    }
    if (r.invalid || (table.count && (!r.haveZ || !r.haveVisibility))) {
        snprintf(why, size, "incomplete WalControl window table");
        return false;
    }
    if (!table.count) {
        snprintf(why, size, "no window in WalControl's dump (pid %ld)", r.pid);
        return false;
    }
    return true;
}

void logTable(const Table &table) {
    char text[600];
    size_t used = 0;
    text[0] = 0;
    for (int i = 0; i < table.count && used + 32 < sizeof(text); ++i) {
        const Window &w = table.windows[i];
        used += static_cast<size_t>(snprintf(text + used, sizeof(text) - used, " 0x%x z=%ld%s",
                                             w.id, w.z, w.visible ? " visible" : ""));
    }
    nbt_logf("WAL windows:%s", text);
}

} // namespace wal
} // namespace display
} // namespace nbt

#endif // NBT_WAL_DISPLAY
