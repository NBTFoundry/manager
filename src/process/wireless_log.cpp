// SPDX-License-Identifier: MPL-2.0
// Wireless evidence on the original NBT (nbt/process/wireless_log.hpp).
#include "nbt/process/wireless_log.hpp"

#include "nbt/core/mutex.hpp"
#include "nbt/firewall.h"
#include "nbt/log.h"
#include "nbt/log/app_log.hpp"
#include "nbt/platform/unit.hpp"
#include "nbt/util.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

namespace nbt {
namespace process {

namespace {

enum { kQueueMax = 16, kLineMax = 160 };

core::StaticMutex wirelessLock = NBT_STATIC_MUTEX_INITIALIZER;
uint64_t epochMs;   // the first line's time; 0: none yet
unsigned lineCount; // lines logged by this process
char queued[kQueueMax][kLineMax];
unsigned queuedCount;

const char *const kGapErrors[] = {"NONE",     "TIMEOUT",     "BUSY",          "STATE",
                                  "LINKKEY",  "DEFAULT",     "REFUSED",       "RFCOMM",
                                  "SECURITY", "MISSING_KEY", "INVALID_PARAM", "ALREADY_CONNECTED",
                                  "NO_SLC",   "PAGE_TIMEOUT"};

uint64_t nowMs() {
    uint64_t now = 0;
    return nbt_monotonic_ms(&now) ? 0 : now;
}

} // namespace

bool wirelessLogOn() {
    return platform::unit().apTool != NULL;
}

void wirelessLog(const char *format, ...) {
    if (!wirelessLogOn()) {
        return;
    }
    char text[kLineMax - 24];
    va_list args;
    va_start(args, format);
    vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    char line[kLineMax];
    {
        core::LockGuard lock(wirelessLock);
        if (lineCount > kWirelessLinesMax) {
            return;
        }
        const uint64_t now = nowMs();
        if (!epochMs) {
            epochMs = now ? now : 1;
        }
        if (lineCount++ == kWirelessLinesMax) {
            snprintf(line, sizeof(line), "wireless: further lines not logged");
        } else {
            snprintf(line, sizeof(line), "wireless: +%lu %s",
                     static_cast<unsigned long>(now >= epochMs ? now - epochMs : 0), text);
        }
        if (queuedCount < kQueueMax) {
            memcpy(queued[queuedCount++], line, strlen(line) + 1);
        }
    }
    nbt_logf("%s", line);
}

void wirelessLogDrain(log::AppLog &log) {
    if (!wirelessLogOn()) {
        return;
    }
    char lines[kQueueMax][kLineMax];
    unsigned count = 0;
    {
        core::LockGuard lock(wirelessLock);
        count = queuedCount;
        if (count) {
            memcpy(lines, queued, sizeof(queued[0]) * count);
            queuedCount = 0;
        }
    }
    for (unsigned i = 0; i < count; ++i) {
        log.note("%s", lines[i]);
    }
}

const char *btGapNbtErrorName(uint32_t nbtErr) {
    return nbtErr < sizeof(kGapErrors) / sizeof(kGapErrors[0]) ? kGapErrors[nbtErr] : "?";
}

const char *wirelessNodeKind(const char *path) {
    struct stat st;
    if (!path || stat(path, &st)) {
        return "absent";
    }
    return S_ISCHR(st.st_mode) ? "chr" : S_ISREG(st.st_mode) ? "file" : "other";
}

void wirelessPacketFilter(const char *app, const char *iface, unsigned port, int added, int error) {
    if (!wirelessLogOn()) {
        return;
    }
    if (added) {
        wirelessLog("pf %s:%u refused errno=%d", iface, port, error);
        return;
    }
    unsigned index = 0, count = 0;
    int running = -1;
    const int found =
        nbt_firewall_app_find(app, iface, static_cast<uint16_t>(port), &index, &count, &running);
    const int findError = errno;
    const char *filter = running > 0 ? "on" : running == 0 ? "off" : "?";
    if (found > 0) {
        wirelessLog("pf %s:%u added rule=%u/%u filter=%s", iface, port, index, count, filter);
    } else if (!found) {
        wirelessLog("pf %s:%u added rule=missing/%u filter=%s", iface, port, count, filter);
    } else {
        wirelessLog("pf %s:%u added rule=unread errno=%d filter=%s", iface, port, findError,
                    filter);
    }
}

} // namespace process
} // namespace nbt
