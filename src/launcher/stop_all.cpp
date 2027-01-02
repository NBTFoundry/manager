// SPDX-License-Identifier: MPL-2.0
#include "nbt/app_host.h"
#include "nbt/core/system.hpp"
#include "nbt/launcher/door.hpp"
#include "nbt/log.h"
#include "nbt/process/audio_mixer.hpp"
#include "nbt/time_limits.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

namespace nbt {
namespace launcher {
namespace {

// A host gives its application a few seconds to end, then ends it.
const uint64_t kAskAgainMs = 2000;

// Who holds a lock of the manager's own; 0: nobody (or not to be told).
pid_t holder(nbt_fs *fs, nbt_fs_path_kind kind) {
    const int fd = nbt_fs_open(fs, kind, "manager", NULL, NBT_FS_READ);
    if (fd < 0) {
        return 0;
    }
    struct flock lock;
    memset(&lock, 0, sizeof(lock));
    lock.l_type = F_WRLCK;
    lock.l_whence = SEEK_SET;
    lock.l_len = 1;
    const bool known = !fcntl(fd, F_GETLK, &lock) && lock.l_type == F_WRLCK;
    close(fd);
    return known && lock.l_pid > 1 && lock.l_pid != getpid() ? lock.l_pid : 0;
}

// Everything that still runs, asked to end when `ask`.
unsigned running(nbt_fs *fs, bool ask) {
    static char apps[NBT_APP_LIST_MAX][NBT_APP_NAME_MAX + 1];
    unsigned found = 0;
    const int count = nbt_fs_list_apps(fs, apps);
    for (int i = 0; i < count; ++i) {
        const bool host = nbt_app_host_pid(fs, apps[i]) > 0;
        const bool service = nbt_app_service_pid(fs, apps[i]) > 0;
        found += host + service;
        if (ask && host) {
            (void)nbt_app_host_signal(fs, apps[i], SIGTERM);
        }
        if (ask && service) {
            (void)nbt_app_service_signal(fs, apps[i], SIGTERM);
        }
    }
    static const nbt_fs_path_kind kOwn[] = {NBT_FS_MANAGER_LOCK, NBT_FS_DOOR_LOCK};
    for (size_t i = 0; i < sizeof(kOwn) / sizeof(kOwn[0]); ++i) {
        const pid_t pid = holder(fs, kOwn[i]);
        found += pid > 0;
        if (ask && pid > 0) {
            (void)kill(pid, SIGTERM);
        }
    }
    // The launcher that supervises the GUI ends after it: waited for, not asked.
    return found + (holder(fs, NBT_FS_MANAGER_OPERATION_LOCK) > 0);
}

} // namespace

int stopAll(nbt_fs *fs, FILE *out) {
    (void)nbt_log_open(fs, "launcher");
    const core::Result<uint64_t> start = core::monotonicMs();
    if (!start.get()) {
        return 1;
    }
    unsigned left = running(fs, true);
    nbt_logf("stop all: %u running", left);
    uint64_t asked = start.value();
    while (left) {
        const struct timespec step = {0, 100 * 1000 * 1000};
        (void)nanosleep(&step, NULL);
        const core::Result<uint64_t> now = core::monotonicMs();
        if (!now.get() || now.value() - start.value() >= NBT_STOP_ALL_MS) {
            break;
        }
        const bool ask = now.value() - asked >= kAskAgainMs; // one that started meanwhile
        asked = ask ? now.value() : asked;
        left = running(fs, ask);
    }
    const bool mixer = !process::endIdleMixer(); // its last application has gone
    nbt_logf("stop all: %u left%s", left, mixer ? ", and the audio mixer" : "");
    if (left) {
        fprintf(out, "STOP_ALL LEFT %u\n", left);
    } else {
        fprintf(out, "STOP_ALL OK\n");
    }
    return left ? 1 : 0;
}

} // namespace launcher
} // namespace nbt
