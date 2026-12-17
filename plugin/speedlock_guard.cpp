// SPDX-License-Identifier: MPL-2.0
#include "speedlock_guard.hpp"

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

const char kPath[] = "/var/opt/nbt-manager/state/manager/speedlock-guard";
// Advance only when a new speedlock-bypass revision should get a fresh try.
const char kBuild[] = "speedlock-bypass-v1";
enum State { kUnread, kAllowed, kOff };
State state = kUnread;
uint64_t closesAt = 0; // 0: no window open

/* "<revision>\n<off>\n"; false when absent or from another revision. */
bool readGuard(bool &off) {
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
    unsigned offFlag = 0;
    if (n <= 0 || static_cast<size_t>(n) <= build || memcmp(text, kBuild, build) ||
        text[build] != '\n' || sscanf(text + build + 1, "%u", &offFlag) != 1) {
        return false;
    }
    off = offFlag != 0;
    return true;
}

void writeGuard(bool off) {
    char text[64];
    const int n = snprintf(text, sizeof(text), "%s\n%u\n", kBuild, off ? 1u : 0u);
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
        nbt_logf("speedlock bypass: guard not written (errno %d)", errno);
    }
}

} // namespace

bool speedlockGuardAllows() {
    if (state == kUnread) {
        bool off = false;
        if (readGuard(off)) { // a window was open when iDrive last stopped, or already tripped
            if (!off) {
                writeGuard(true);
                (void)nbt_log_open_path(NBT_LOG_PATH, "plugin");
                nbt_logf("speedlock bypass: iDrive stopped after call; disabled for this build");
            }
            state = kOff;
        } else {
            state = kAllowed;
        }
    }
    return state == kAllowed;
}

void speedlockGuardOpen(uint64_t now) {
    writeGuard(false);
    closesAt = now + kSpeedlockGuardMs;
}

void speedlockGuardPoll(uint64_t now) {
    if (closesAt && now >= closesAt) {
        closesAt = 0;
        if (unlink(kPath) && errno != ENOENT) {
            nbt_logf("speedlock bypass: guard not removed (errno %d)", errno);
        }
    }
}

} // namespace plugin
} // namespace nbt
