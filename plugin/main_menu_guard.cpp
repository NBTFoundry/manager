// SPDX-License-Identifier: MPL-2.0
#include "main_menu_guard.hpp"

#include "launcher_spawn.hpp"
#include "nbt/log.h"
#include "nbt/model/main_menu.hpp"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

namespace nbt {
namespace plugin {
namespace {

const char kGuard[] = "/var/opt/nbt-manager/state/manager/main-menu-guard";
const char kApplied[] = "/var/opt/nbt-manager/manager/main-menu-applied";
const char kSetting[] = "/var/opt/nbt-manager/manager/main-menu";
uint64_t startedMs = 0;
bool watching = false;

/* A file the manager wrote (ours, regular, one link); its length, or -1. */
ssize_t readOwned(const char *path, char *text, size_t size) {
    int flags = O_RDONLY | O_NONBLOCK;
#ifdef O_NOFOLLOW
    flags |= O_NOFOLLOW;
#endif
    const int fd = open(path, flags);
    if (fd < 0) {
        return -1;
    }
    struct stat st;
    const bool owned = !fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_uid == geteuid() &&
                       st.st_nlink == 1 && !(st.st_mode & 0022);
    const ssize_t n = owned ? read(fd, text, size) : -1;
    close(fd);
    return n;
}

bool applied() {
    char text[8];
    return readOwned(kApplied, text, sizeof(text)) == 3 && !memcmp(text, "on\n", 3);
}

void writeGuard(const model::MainMenuGuard &record) {
    char text[32];
    const size_t n = model::mainMenuGuardFormat(record, text, sizeof(text));
    const int fd = n ? open(kGuard, O_WRONLY | O_CREAT | O_TRUNC, 0600) : -1;
    if (fd < 0) {
        logError("main menu entry: guard not written", errno);
        return;
    }
    const bool written = write(fd, text, n) == static_cast<ssize_t>(n) && !fsync(fd);
    close(fd);
    if (!written) {
        logError("main menu entry: guard not written", errno);
    }
}

} // namespace

void mainMenuGuardStart(uint64_t now) {
    if (!applied()) {
        return;
    }
    char text[32];
    model::MainMenuGuard record = {0, false};
    const ssize_t n = readOwned(kGuard, text, sizeof(text));
    if (n > 0 && !model::mainMenuGuardParse(text, static_cast<size_t>(n), record)) {
        record.stops = 0;
        record.open = false;
    }
    (void)nbt_log_open_path(NBT_LOG_PATH, "plugin");
    if (model::mainMenuGuardStart(record)) {
        writeGuard(record);
        startedMs = now;
        watching = true;
        nbt_logf("main menu entry: iDrive start %u with it", record.stops + 1);
        return;
    }
    // The setting off, so no restart from the manager applies it again.
    (void)unlink(kSetting);
    (void)unlink(kApplied);
    (void)unlink(kGuard);
    logError("main menu entry: iDrive stopped twice within a minute of starting with it; "
             "back in the Media list",
             0);
    if (!spawnLauncher("--entry-reset", false)) {
        logError("main menu entry: the launcher did not start; the next opening puts it back",
                 errno);
    }
}

void mainMenuGuardPoll(uint64_t now) {
    if (!watching || now < startedMs || now - startedMs < model::kMainMenuGuardMs) {
        return;
    }
    watching = false;
    if (unlink(kGuard) && errno != ENOENT) {
        logError("main menu entry: guard not removed", errno);
        return;
    }
    (void)nbt_log_open_path(NBT_LOG_PATH, "plugin");
    nbt_logf("main menu entry: iDrive has run a minute with it");
}

} // namespace plugin
} // namespace nbt
