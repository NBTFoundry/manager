// SPDX-License-Identifier: MPL-2.0
/* The worker's slow steps on the WorkerJob thread (worker_job.hpp): each
 * starts here with its TaskContext filled, and ends in finishTask() on the
 * loop, which logs how long it took and continues the step it belongs to.
 * busy() keeps everything that would touch the same files out meanwhile. */
#include "nbt/worker/worker.hpp"

#include "nbt/install_progress.h"
#include "nbt/log.h"
#include "nbt/worker/usb_files.hpp"

#include <errno.h>
#include <stdio.h>
#include <string.h>

namespace nbt {
namespace worker {

bool Worker::initializeJobs() {
    return job_.initialize();
}

bool Worker::busy() const {
    return state_.state == State::Installing || job_.running() || setupReady_ || selfTestReady_;
}

void Worker::sets(fd_set *readers, int *highest) const {
    job_.sets(readers, highest);
}

void Worker::startTask(uint64_t nowMs) {
    task_.fs = root_.legacy();
    if (task_.task == Task::InstallNew) {
        nbt_install_step(NBT_STEP_DECOMPRESS, 0); // until the job writes the executable
    }
    if (job_.start(runTask, &task_)) {
        return;
    }
    // Without a thread the step still runs, on the loop as before.
    nbt_logf("%s %s: no thread (errno %d); on the loop", taskName(task_.task), task_.app, errno);
    runTask(&task_);
    (void)finishTask(nowMs);
}

bool Worker::finishTask(uint64_t nowMs) {
    if (job_.running() && !job_.done()) {
        return false;
    }
    const Task task = task_.task;
    if (task == Task::None) {
        return false;
    }
    task_.task = Task::None;
    // Why it failed too (car, 0.13.0: FBNeo's 45 MB update, "install copy
    // fbneo: 4347 ms (failed)" with 65 MiB free and nothing to tell why).
    char outcome[160] = "";
    if (task_.result < 0) {
        task_.error[sizeof(task_.error) - 1] = 0;
        snprintf(outcome, sizeof(outcome), task_.error[0] ? " (failed: %s)" : " (failed)",
                 task_.error);
    } else if (task_.result > 0) {
        snprintf(outcome, sizeof(outcome), " (on trial)"); // SETUP while an update is on trial
    }
    nbt_logf("%s %s: %llu ms%s", taskName(task), task_.app[0] ? task_.app : "manager",
             static_cast<unsigned long long>(task_.elapsedMs), outcome);
    switch (task) {
    case Task::VerifyNew:
    case Task::VerifyInstalled:
        verified();
        if (cancelAfterTask_ != Ended::None) {
            const Ended ended = cancelAfterTask_;
            cancelAfterTask_ = Ended::None;
            clearTask(task_);
            cancel(nowMs, ended);
            return true;
        }
        if (state_.batch.phase == BatchPhase::Installing) { // checked again: its install
            clearTask(task_);
            batchChecked(nowMs);
            return true;
        }
        if (state_.batch.uploading) { // kept for the batch's review, or left out
            clearTask(task_);
            if (state_.state == State::Verified) {
                batchKeep(nowMs);
            } else {
                batchLeaveOut(nowMs);
            }
            return true;
        }
        // An update of a run the driver approved, asking for nothing new
        // (update_run.hpp): installed without another review.
        if (state_.state == State::Verified && state_.run.current && state_.run.approved &&
            !state_.newApp && !state_.managerUpdate && !state_.newPermissions) {
            clearTask(task_);
            nbt_logf("update run: %s %s (%u of %u) approved with the run", state_.app,
                     state_.pending.version, updateRunIndex(state_.run), state_.run.total);
            (void)approveUpdate(state_.pending.package_hash, nowMs);
            return true;
        }
        break;
    case Task::InstallNew:
        installNewDone();
        break;
    case Task::InstallUpdate:
        installCopied(nowMs);
        break;
    case Task::Setup:
        setupReady_ = true; // until takeSetup()
        return true;
    case Task::SelfTest:
        selfTestReady_ = true; // until takeSelfTest()
        return true;
    case Task::FilesScan:
    case Task::FilesImport:
        task_.usb->end(task_.result);
        break;
    default:
        break;
    }
    clearTask(task_);
    return true;
}

bool Worker::startSelfTest() {
    if (busy() || taskPending()) {
        return false;
    }
    clearTask(task_);
    task_.task = Task::SelfTest;
    startTask(0);
    return true;
}

bool Worker::takeSelfTest(int *result, SelfTestPrepared *prepared) {
    (void)finishTask(0);
    if (!selfTestReady_) {
        return false;
    }
    selfTestReady_ = false;
    *result = task_.result;
    *prepared = task_.selfTest;
    clearTask(task_);
    return true;
}

bool Worker::startFiles(UsbFiles &usb, bool importing, uint64_t nowMs) {
    if (busy() || taskPending()) {
        return false;
    }
    clearTask(task_);
    task_.task = importing ? Task::FilesImport : Task::FilesScan;
    task_.usb = &usb;
    snprintf(task_.app, sizeof(task_.app), "%s", usb.app());
    usb.begin(importing);
    startTask(nowMs);
    return true;
}

bool Worker::startSetup(const char *hmiRoot) {
    if (busy() || !hmiRoot) {
        return false;
    }
    clearTask(task_);
    task_.task = Task::Setup;
    task_.hmiRoot = hmiRoot;
    startTask(0);
    return true;
}

bool Worker::takeSetup(int *result, unsigned *changed, char *error, size_t size) {
    (void)finishTask(0); // the loop's poll may not have collected it yet
    if (!setupReady_) {
        return false;
    }
    setupReady_ = false;
    *result = task_.result;
    *changed = task_.changed;
    snprintf(error, size, "%s", task_.error);
    clearTask(task_);
    return true;
}

} // namespace worker
} // namespace nbt
