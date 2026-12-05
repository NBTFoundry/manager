// SPDX-License-Identifier: MPL-2.0
#include "entry_guard.hpp"

#include "nbt/log.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

namespace nbt {
namespace plugin {
namespace {

const char kPath[] = "/var/opt/nbt-manager/state/manager/entries-guard";
// Advance only when entry visibility changes need a fresh recovery attempt.
// Rebuilding unchanged code must keep both its guard history and binary intact.
const char kBuild[] = "entry-visibility-v1";
enum State { kUnread, kAllowed, kOff };
State state = kUnread;
unsigned failures = 0;
uint64_t closesAt = 0; // 0: no window open

/* "<revision>\n<failures> <off>\n"; false when absent or from another revision. */
bool readGuard(unsigned &count, bool &off) {
    int flags = O_RDONLY | O_NONBLOCK;
#ifdef O_NOFOLLOW
    flags |= O_NOFOLLOW;
#endif
    const int fd = open(kPath, flags);
    if (fd < 0) {
        return false;
    }
    struct stat st;
    char text[64] = {};
    const bool owned = !fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_uid == geteuid();
    const ssize_t n = owned ? read(fd, text, sizeof(text) - 1) : -1;
    close(fd);
    const size_t build = strlen(kBuild);
    unsigned value = 0, offFlag = 0;
    if (n <= 0 || static_cast<size_t>(n) <= build || memcmp(text, kBuild, build) ||
        text[build] != '\n' || sscanf(text + build + 1, "%u %u", &value, &offFlag) != 2) {
        return false;
    }
    count = value;
    off = offFlag != 0;
    return true;
}

void writeGuard(unsigned count, bool off) {
    char text[64];
    const int n = snprintf(text, sizeof(text), "%s\n%u %u\n", kBuild, count, off ? 1u : 0u);
    const int fd = open(kPath, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0 || n <= 0) {
        if (fd >= 0) {
            close(fd);
        }
        return;
    }
    const bool written = write(fd, text, static_cast<size_t>(n)) == n && !fsync(fd);
    close(fd);
    if (!written) {
        nbt_logf("App shortcut entries: guard not written (errno %d)", errno);
    }
}

} // namespace

bool entryGuardAllows() {
    if (state == kUnread) {
        unsigned count = 0;
        bool off = false;
        if (readGuard(count, off)) { // a window was open when iDrive last stopped
            count = off ? count : count + 1;
            off = off || count >= 2;
            writeGuard(count, off);
            (void)nbt_log_open_path(NBT_LOG_PATH, "plugin");
            nbt_logf("App shortcut entries: iDrive stopped while their visibility changed "
                     "(%u time(s))%s",
                     count, off ? "; hiding off, all shown" : "");
        }
        failures = count;
        state = off ? kOff : kAllowed;
    }
    return state == kAllowed;
}

void entryGuardOpen(uint64_t now) {
    writeGuard(failures, false);
    closesAt = now + kEntryGuardMs;
}

void entryGuardPoll(uint64_t now) {
    if (closesAt && now >= closesAt) {
        closesAt = 0;
        failures = 0;
        if (unlink(kPath) && errno != ENOENT) {
            nbt_logf("App shortcut entries: guard not removed (errno %d)", errno);
        }
    }
}

} // namespace plugin
} // namespace nbt
