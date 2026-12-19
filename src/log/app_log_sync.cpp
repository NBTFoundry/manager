// SPDX-License-Identifier: MPL-2.0
/* The application log's syncs: on the log's own thread (FileSyncer), so a slow
 * disk never holds up the host's loop; here only when the thread cannot. */
#include "nbt/log/app_log.hpp"

#include "nbt/util.h"

#include <errno.h>
#include <fcntl.h>
#include <unistd.h>

namespace nbt {
namespace log {

void AppLog::sync() {
    uint64_t now = 0;
    if (fd_ >= 0 && dirty_) {
        if (fsync(fd_)) {
            failed(Sync, "sync", errno);
        } else {
            dirty_ = false;
        }
    }
    if (!nbt_monotonic_ms(&now)) {
        syncedMs_ = now;
    }
}

void AppLog::reportSyncError() {
    const int error = syncer_.takeError();
    if (error) {
        failed(Sync, "sync", error);
    }
}

void AppLog::syncLater() {
    reportSyncError();
    if (fd_ < 0 || !dirty_ || !syncer_.idle()) {
        return; // a sync under way: what it leaves goes with the next
    }
    const int copy = dup(fd_);
    if (copy >= 0) {
        (void)fcntl(copy, F_SETFD, FD_CLOEXEC); // the application gets the pipe, not this
    }
    if (copy < 0 || !syncer_.submit(copy)) {
        if (copy >= 0) {
            close(copy);
        }
        sync();
        return;
    }
    dirty_ = false;
    uint64_t now = 0;
    if (!nbt_monotonic_ms(&now)) {
        syncedMs_ = now;
    }
}

void AppLog::syncDue() {
    uint64_t now = 0;
    if (dirty_ && !nbt_monotonic_ms(&now) &&
        (now < syncedMs_ || now - syncedMs_ >= kAppLogSyncMs)) {
        syncLater();
    } else {
        reportSyncError();
    }
}

void AppLog::flush() {
    syncer_.drain();
    reportSyncError();
    sync();
}

} // namespace log
} // namespace nbt
