// SPDX-License-Identifier: MPL-2.0
/* WalServer's window table (wal_layer.hpp): `WalControl info` writes it only to the system log,
 * a block per window ("[wal] Window id: 1052", "[wal] Z-Order: 3", "[wal] Is visible: yes"),
 * after the start line its library writes ("[wal::libwal] version = ..., pid = <pid>"). The
 * log keeps older dumps too: only the lines after this run's start line count. */
#include "wal_layer.hpp"

#if NBT_WAL_DISPLAY

#include "layer_tool.hpp"
#include "nbt/core/system.hpp"
#include "nbt/core/unique_fd.hpp"
#include "nbt/log.h"
#include "nbt/manager_refresh.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

namespace nbt {
namespace display {
namespace wal {
namespace {

const unsigned kLogMs = 8000; // sloginfo on a car can take seconds

struct Reader {
    Table *table;
    long pid;      // WalControl's: its start line opens the block that counts
    bool counting; // after that line
    char line[256];
    size_t used;
};

const char *after(const char *line, const char *key) {
    const char *at = strstr(line, key);
    return at ? at + strlen(key) : NULL;
}

bool yes(const char *value) {
    while (*value == ' ') {
        ++value;
    }
    return !strncmp(value, "yes", 3) || !strncmp(value, "true", 4) || !strncmp(value, "1", 1) ||
           !strncmp(value, "on", 2);
}

void parseLine(Reader &r) {
    const char *value = after(r.line, "[wal::libwal] version");
    if (value) { // a WalControl's (or any client's) start: ours opens what counts
        const char *pid = after(value, "pid = ");
        const bool ours = pid && strtol(pid, NULL, 10) == r.pid;
        if (ours) {
            r.table->count = 0;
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
        if (t.count < static_cast<int>(sizeof(t.windows) / sizeof(t.windows[0]))) {
            Window &w = t.windows[t.count++];
            w.id = static_cast<unsigned>(strtoul(value, NULL, 0));
            w.z = -1;
            w.visible = false;
        }
    } else if (last && (value = after(r.line, "[wal] Z-Order:")) != NULL) {
        last->z = strtol(value, NULL, 0);
    } else if (last && (value = after(r.line, "[wal] Is visible:")) != NULL) {
        last->visible = yes(value);
    }
}

void lines(void *context, const char *chunk, size_t size) {
    Reader &r = *static_cast<Reader *>(context);
    for (size_t i = 0; i < size; ++i) {
        if (chunk[i] == '\n') {
            r.line[r.used] = 0;
            parseLine(r);
            r.used = 0;
        } else if (r.used + 1 < sizeof(r.line)) {
            r.line[r.used++] = chunk[i];
        }
    }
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
    const char *const args[] = {"info", NULL};
    char output[128];
    pid_t walControl = 0;
    if (layer_tool::runTool(controlPath(), args, output, sizeof(output), &walControl) != 0) {
        snprintf(why, size, "WalControl info failed (errno %d)", errno);
        return false;
    }
    int ends[2];
    if (pipe(ends)) {
        snprintf(why, size, "no pipe for sloginfo");
        return false;
    }
    core::UniqueFd reader(ends[0]), writer(ends[1]);
    (void)fcntl(reader.get(), F_SETFD, FD_CLOEXEC);
    pid_t child = -1;
    if (nbt_system_log_start(writer.get(), &child)) {
        snprintf(why, size, "sloginfo did not start (errno %d)", errno);
        return false;
    }
    writer.reset();
    Reader r;
    memset(&r, 0, sizeof(r));
    r.table = &table;
    r.pid = static_cast<long>(walControl);
    const core::Result<uint64_t> now = core::monotonicMs();
    const bool whole =
        now.get() && layer_tool::readTool(reader.get(), now.value() + kLogMs, lines, &r);
    if (!whole) {
        (void)kill(child, SIGKILL);
    }
    int status = 0;
    while (waitpid(child, &status, 0) < 0 && errno == EINTR) {
    }
    if (!whole) {
        snprintf(why, size, "sloginfo took longer than %u ms", kLogMs);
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
