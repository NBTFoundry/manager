// SPDX-License-Identifier: MPL-2.0
/* WalServer's window table (wal_layer.hpp): `WalControl info` prints it, a block per window
 * ("[wal] Window id: 1052", "[wal] Z-Order:    3", "[wal] Is visible: true"), between a first
 * line ("[wal] version = 1004f, build date = ...") and a last one ("[wal] TOTAL size = ...").
 * libwal 1004f does so with printf(), whatever its log settings (NBTFoundry/manager#21, #31).
 * A tool that prints no such table may have it in the system log, after the start line its
 * library writes ("[wal::libwal] version = ..., pid = <pid>"): the log is read directly (Slog),
 * its history first, left aside, then what WalControl wrote, which is all there once it has
 * ended; of that, only the lines after its own start line count.
 * Nothing tells whose a window's line is: when another WalControl writes at the same time (the
 * menu and the gamepad watcher are processes of their own), the dump is mixed and asked again. */
#include "wal_layer.hpp"

#if NBT_WAL_DISPLAY

#include "layer_tool.hpp"
#include "nbt/core/system.hpp"
#include "nbt/log.h"

#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

namespace nbt {
namespace display {
namespace wal {
namespace {

// Reads of the log at most: its history (a few hundred KB on a car), then WalControl's dump.
const unsigned kHistoryReads = 4096, kDumpReads = 256;
// A mixed dump is asked again this often at most, and not once this much time has gone: the
// caller has a heartbeat to keep.
const unsigned kAsks = 8;
const uint64_t kAskMs = 600;

struct Reader {
    Table *table;
    long pid; // WalControl's: its start line opens the block that counts
    bool invalid, haveZ, haveVisibility;
    bool mixed;    // with another's dump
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
    return end != value && !errno && out >= -0x7fffffffL && out <= 0x7fffffffL &&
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
            r.invalid = r.mixed = r.haveVisibility = r.haveZ = false;
        } else if (r.counting && pid) {
            r.mixed = true; // it may have cut ours short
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
        if (t.count >= static_cast<int>(sizeof(t.windows) / sizeof(t.windows[0])) ||
            !number(value, id) || id < 0) {
            r.invalid = true;
            return;
        }
        if ((last && (!r.haveZ || !r.haveVisibility)) || t.find(static_cast<unsigned>(id))) {
            r.mixed = true;
            return;
        }
        Window &w = t.windows[t.count++];
        w.id = static_cast<unsigned>(id);
        w.z = -1;
        w.visible = false;
        r.haveZ = r.haveVisibility = false;
    } else if (last && (value = after(r.line, "[wal] Z-Order:")) != NULL) {
        r.mixed = r.mixed || r.haveZ;
        r.invalid = r.invalid || !number(value, last->z);
        r.haveZ = true;
    } else if (last && (value = after(r.line, "[wal] Is visible:")) != NULL) {
        r.mixed = r.mixed || r.haveVisibility;
        r.invalid = r.invalid || !visibility(value, last->visible);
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

/* The table as WalControl printed it: whole, from its first line to its last, or refused. Lines
 * that are not the table's (the tool's other output) are left aside. */
enum Printed { kNotPrinted, kBroken, kWhole };
Printed printedTable(Table &table, const char *output, size_t size) {
    const char *text = strstr(output, "[wal] version = ");
    if (!text) {
        return kNotPrinted;
    }
    Reader r;
    memset(&r, 0, sizeof(r));
    r.table = &table;
    r.counting = true;
    bool ended = false;
    while (*text) {
        const size_t length = strcspn(text, "\n");
        if (length >= sizeof(r.line)) {
            r.invalid = true; // cut, a field could read as another
            break;
        }
        memcpy(r.line, text, length);
        r.line[length] = 0;
        r.line[strcspn(r.line, "\r")] = 0;
        ended = ended || !strncmp(r.line, "[wal] TOTAL ", 12);
        parseLine(r);
        text += length + (text[length] == '\n');
    }
    const bool cut = strlen(output) + 1 >= size;
    return ended && !cut && table.count && r.haveZ && r.haveVisibility && !r.invalid && !r.mixed
               ? kWhole
               : kBroken;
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

// The table from the system log, which holds it once the tool (`pid`) has ended.
static bool loggedTable(Slog &log, long pid, Table &table, char *why, size_t size, bool &again) {
    Reader r;
    memset(&r, 0, sizeof(r));
    r.table = &table;
    r.pid = pid;
    const int read = log.read(line, &r, kDumpReads);
    if (read != 1) {
        snprintf(why, size, "the system log could not be read after WalControl (errno %d)", errno);
        return false;
    }
    if (r.invalid) {
        snprintf(why, size, "incomplete WalControl window table");
        return false;
    }
    again = r.mixed || !table.count || !r.haveZ || !r.haveVisibility;
    if (r.mixed || (table.count && again)) {
        snprintf(why, size, "incomplete WalControl window table (mixed with another's)");
    } else if (again) {
        snprintf(why, size, "no window in WalControl's dump (pid %ld)", r.pid);
    }
    return !again;
}

// One question. `again`: the answer was mixed with another's, or is not there.
static bool ask(Table &table, char *why, size_t size, bool &again) {
    table.count = 0;
    again = false;
    // Not on the stack: the application host asks from a thread with the default one. One caller
    // per process (wal_events.cpp), the log opened and closed at each question.
    static Slog log;
    static char output[32768];  // a few KB on a unit, about 700 bytes a window
    static bool prints = false; // this unit's tool prints it: the log is not looked at
    const bool logged = !prints && log.open() && log.read(skip, NULL, kHistoryReads) == 1;
    const int logError = errno;
    const char *const args[] = {"info", NULL};
    pid_t walControl = 0;
    if (layer_tool::runTool(controlPath(), args, output, sizeof(output), &walControl) != 0) {
        snprintf(why, size, "WalControl info failed (errno %d)", errno);
        log.close();
        return false;
    }
    const Printed printed = printedTable(table, output, sizeof(output));
    bool whole = printed == kWhole;
    if (printed == kBroken) {
        snprintf(why, size, "incomplete WalControl window table");
    } else if (printed == kNotPrinted && prints) {
        snprintf(why, size, "WalControl printed no window table");
        again = true; // the next question looks at both
    } else if (printed == kNotPrinted && !logged) {
        snprintf(why, size, "the system log could not be read (errno %d)", logError);
    } else if (printed == kNotPrinted) {
        whole = loggedTable(log, static_cast<long>(walControl), table, why, size, again);
    }
    log.close();
    prints = printed != kNotPrinted;
    return whole;
}

bool readTable(Table &table, char *why, size_t size) {
    const core::Result<uint64_t> start = core::monotonicMs();
    for (unsigned i = 1;; ++i) {
        bool again = false;
        if (ask(table, why, size, again)) {
            return true;
        }
        const core::Result<uint64_t> now = core::monotonicMs();
        if (!again || i >= kAsks || !start.get() || !now.get() ||
            now.value() - start.value() >= kAskMs) {
            table.count = 0;
            return false;
        }
        // Not in step with the other, which may ask again too.
        (void)poll(NULL, 0, static_cast<int>(3 + (static_cast<unsigned>(getpid()) + i * 7) % 17));
    }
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
