// SPDX-License-Identifier: MPL-2.0
#include "nbt/launcher/supervisor.hpp"

#include "nbt/display/layer_manager.hpp"
#include "nbt/launcher/gui_watch.hpp"
#include "nbt/launcher/manager_crash.hpp"
#include "nbt/launcher/manager_worker.hpp"
#include "nbt/launcher/slot_select.hpp"
#include "nbt/launcher/slot_store.hpp"
#include "nbt/launcher/update_handover.hpp"
#include "nbt/log.h"
#include "nbt/manager_stage.h"
#include "nbt/manager_supervisor.h"
#include "nbt/process/child_process.hpp"
#include "nbt/util.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

namespace nbt {
namespace launcher {
namespace {

const unsigned kOpenLockMs = 5000; // for the manager operation lock
const unsigned kSilentTrials = 2;

core::Result<core::UniqueFd> waitGuiLock(const storage::ManagedRoot &root) {
    core::Result<core::UniqueFd> opened =
        root.open(NBT_FS_MANAGER_LOCK, "manager", NULL, NBT_FS_OPEN_LOCK);
    if (!opened.ok()) {
        return core::Result<core::UniqueFd>::failure(opened.status());
    }
    core::UniqueFd fd(opened.value().release());
    struct flock lock;
    memset(&lock, 0, sizeof(lock));
    lock.l_type = F_WRLCK;
    lock.l_whence = SEEK_SET;
    const struct timespec pauseTime = {0, 100000000};
    for (unsigned i = 0; i < 100; ++i) {
        if (!fcntl(fd.get(), F_SETLK, &lock)) {
            return core::Result<core::UniqueFd>::success(std::move(fd));
        }
        if (errno != EACCES && errno != EAGAIN && errno != EINTR) {
            break;
        }
        nanosleep(&pauseTime, NULL);
    }
    return core::Result<core::UniqueFd>::failure(
        core::Status::fromErrno("manager GUI lock failed"));
}

/* `enough`: no further start of this trial. */
core::Status restart(SlotStore &store, bool trial, const char *reason, bool enough) {
    const time_t now = time(NULL);
    if (now == static_cast<time_t>(-1)) {
        return core::Status::fromErrno("restart clock failed");
    }
    core::Result<unsigned> delay = enough ? core::Result<unsigned>::failure(core::Status::error(
                                                ELOOP, "manager restart limit reached"))
                                          : store.recordRestart(static_cast<uint64_t>(now));
    if (!delay.ok()) {
        // The failure is logged even when no restart follows (dev26 showed only the limit).
        nbt_logf("%s; no restart: %s", reason, delay.status().message());
        if (delay.status().code() == ELOOP && trial) {
            nbt_logf("restart limit reached; restoring known-good slot");
            const core::Status rolledBack = store.rollback();
            if (!rolledBack.ok()) {
                return rolledBack;
            }
        }
        return delay.status();
    }
    nbt_logf("%s; restart in %u ms", reason, delay.value());
    struct timespec pauseTime = {static_cast<time_t>(delay.value() / 1000),
                                 static_cast<long>(delay.value() % 1000) * 1000000L};
    while (nanosleep(&pauseTime, &pauseTime) && errno == EINTR) {
    }
    return core::Status();
}

core::Status failure(const char *message) {
    return core::Status::error(errno ? errno : EIO, message);
}

/* The manager operation lock again on its own descriptor: staging opened and
 * closed the file, which drops this process's lock (POSIX). */
core::Status relockOperation(const core::UniqueFd &operation) {
    struct flock lock;
    memset(&lock, 0, sizeof(lock));
    lock.l_type = F_WRLCK;
    lock.l_whence = SEEK_SET;
    return fcntl(operation.get(), F_SETLK, &lock)
               ? core::Status::fromErrno("manager operation lock lost while staging")
               : core::Status();
}

} // namespace

core::Status Supervisor::run(storage::ManagedRoot &root) {
    if (!root.valid()) {
        return core::Status::error(EINVAL, "manager root is not initialized");
    }
    // The boot's door or automatic starts may hold it just as the driver opens the manager.
    core::Result<core::UniqueFd> operationResult = root.managerOperationLock(kOpenLockMs);
    if (!operationResult.ok()) {
        return operationResult.status();
    }
    core::UniqueFd operation(operationResult.value().release());
    core::Result<core::UniqueFd> guardResult = waitGuiLock(root);
    if (!guardResult.ok()) {
        return guardResult.status();
    }
    core::UniqueFd guiGuard(guardResult.value().release());

    SlotStore store(root);
    nbt_manager_state state;
    bool trial = false;
    core::Status status = selectSlot(root, store, state, trial);
    if (!status.ok()) {
        return status;
    }
    status = guiGuard.close();
    if (!status.ok()) {
        return status;
    }

    UpdateHandover handover(root);
    // The next GUI follows one that left iDrive held: "1" an update, "2" a lost worker.
    const char *handoverStart = NULL;
    unsigned silent = 0;
    for (;;) {
        uint64_t now;
        if (nbt_monotonic_ms(&now)) {
            return failure("monotonic clock failed");
        }
        char reason[96];
        reason[0] = 0;
        Ended ended = Ended::Failed;
        pid_t guiPid = 0;
        int guiFault = 0;
        ManagerWorker worker;
        core::Result<core::UniqueFd> channel = worker.start(root, state.active.slot);
        if (!channel.ok()) {
            snprintf(reason, sizeof(reason), "manager worker start failed (%s)",
                     strerror(channel.status().code()));
            if (handoverStart) { // no GUI follows now: let iDrive go
                handover.abandon();
                handoverStart = NULL;
            }
        } else {
            if (handoverStart) {
                handover.stopBeats(); // the new GUI writes its own line first thing
                (void)setenv(NBT_MANAGER_HANDOVER_ENV, handoverStart, 1);
            }
            core::Result<process::ChildProcess> started = process::ChildProcess::startManager(
                root, state.active.slot, channel.value().get(), now);
            (void)unsetenv(NBT_MANAGER_HANDOVER_ENV);
            handoverStart = NULL;
            channel.value().reset();
            if (!started.ok()) {
                snprintf(reason, sizeof(reason), "manager GUI start failed (%s)",
                         strerror(started.status().code()));
            } else {
                process::ChildProcess gui = std::move(started.value());
                guiPid = gui.pid();
                nbt_logf("GUI started, pid %d", static_cast<int>(guiPid));
                status = watchGui(gui, worker, store, state, trial, handover, ended, reason,
                                  sizeof(reason), guiFault);
                // However the GUI ended, iDrive gets the panel back, from an app too.
                if (display::restore()) {
                    nbt_logf("GUI left a surface on the panel; iDrive restored");
                }
                display::endTools(); // none of those calls stays behind, unended
                if (!status.ok()) {
                    return status;
                }
            }
        }
        worker.stop(ended == Ended::Held); // the GUI is gone: the worker sees its channel close
        if (ended == Ended::Update) {
            // The approved release now, as the next opening would; iDrive stays
            // held meanwhile, and the new GUI shows itself at once.
            nbt_manager_slot checked;
            (void)nbt_manager_stage_requested(root.legacy(), &checked);
            status = relockOperation(operation);
            if (!status.ok()) {
                return status;
            }
            (void)handover.rearm();
            status = selectSlot(root, store, state, trial, &checked);
            if (!status.ok()) {
                return status;
            }
            handoverStart = handover.continuous() ? "1" : NULL;
            if (!handoverStart) {
                nbt_logf("update handover: iDrive released (%s); the driver opens the new release",
                         handover.broken());
                handover.abandon();
            }
            continue;
        }
        const bool held = ended == Ended::Held;
        const bool overdue = handover.takeOverdue();
        const bool silentWorker = held || overdue || guiFault == NBT_PROCESS_FAULT_HEARTBEAT ||
                                  guiFault == NBT_PROCESS_FAULT_NOT_READY;
        if (!held) {
            handover.release();
        }
        if (ended == Ended::Closed) {
            nbt_logf("manager closed");
            return state.restarts ? store.clearRestarts() : core::Status();
        }
        reportManagerCrash(root, state, reason, guiPid, guiFault);
        // An update whose worker stops answering costs 20 s and more each time: twice is enough.
        status = restart(store, trial, reason, trial && silentWorker && ++silent >= kSilentTrials);
        if (status.ok() && !store.load(state).ok()) {
            status = failure("manager state reload failed");
        }
        if (status.ok() && !trial && state.pending) { // the release before it ran (a full disk)
            status = selectSlot(root, store, state, trial);
        }
        if (held) {
            (void)handover.rearm();
            handoverStart = status.ok() && handover.continuous() ? "2" : NULL;
            if (!handoverStart) {
                nbt_logf("iDrive released (%s)", status.ok() ? handover.broken() : "no restart");
                handover.abandon();
            }
        }
        if (!status.ok()) {
            return status;
        }
    }
}

} // namespace launcher
} // namespace nbt

int nbt_manager_supervise(nbt_fs *fs) {
    if (!fs) {
        return -1;
    }
    nbt::storage::ManagedRoot root(*fs);
    nbt::launcher::Supervisor supervisor;
    (void)nbt_log_open(fs, "launcher");
    nbt_logf("open");
    (void)nbt_manager_stage_requested(fs);
    const nbt::core::Status status = supervisor.run(root);
    if (!status.ok()) {
        nbt_logf("%s (%s)", status.message(), strerror(status.code()));
    }
    nbt_log_close();
    return status.ok() ? 0 : -1;
}
