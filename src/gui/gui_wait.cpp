// SPDX-License-Identifier: MPL-2.0
/* The GUI session's heartbeats, its wait between loop turns and its end. */
#include "nbt/gui/gui_session.hpp"

#include "nbt/core/system.hpp"
#include "nbt/display/layer_manager.hpp"
#include "nbt/gui/file_work.hpp"
#include "nbt/gui/gui_stage.hpp"
#include "nbt/gui/phone_wake.hpp"
#include "nbt/gui/shortcut_record.hpp"
#include "nbt/log.h"
#include "nbt/process.h"
#include "nbt/storage/byte_lock.hpp"

#include <errno.h>
#include <fcntl.h>
#include <new>
#include <stdio.h>
#include <sys/select.h>
#include <unistd.h>

namespace nbt {
namespace gui {
namespace {

// A display call may hang for 2 s before the GUI ends by itself (ScreenWindow's deadline), and the
// launcher ends a GUI silent for 3 s: a beat each second left the two to chance.
const unsigned kHeartbeatMs = 500;

// gui.lock is on the disk: with a slow one this held the menu up, just when the worker was late
// for the same reason (simulator, 1 Jan 2027).
struct OverdueJob : FileJob {
    void run() {
        ok = storage::ByteLock::set(fd, overdue ? F_WRLCK : F_UNLCK, NBT_GUI_LOCK_OVERDUE);
    }
    int fd = -1;
    bool overdue = false, ok = false;
};

} // namespace

/* The records this loop looks for three times a second and more are there from the start. QNX asks
 * the disk's driver too for a /dev/shmem file that is missing, and with a slow disk that held the
 * menu up (NBT EVO in the simulator, 1 Jan 2027). Empty: nothing asked for. */
void GuiSession::makeRecords() {
    const char *const paths[] = {shortcutRecordPath(), selfTestStartPath(), appHoldRelayPath()};
    for (size_t i = 0; i < 3; ++i) {
        const int fd = privateRecordOpen(paths[i], true);
        if (fd >= 0) {
            close(fd);
        }
    }
}

void GuiSession::tellOverdue() {
    const bool overdue = channel_.overdue(nowMs_);
    if (!overdueJob_ && config_.readyFd >= 0 && overdue != overdue_) {
        OverdueJob *job = new (std::nothrow) OverdueJob();
        if (!job) {
            return;
        }
        overdueJob_.reset(job);
        job->fd = lockFd_;
        job->overdue = overdue;
        filePostApart(overdueJob_);
        (void)fileWait(overdueJob_);
    }
    if (fileDone(overdueJob_)) {
        const OverdueJob &job = static_cast<const OverdueJob &>(*overdueJob_);
        overdue_ = job.ok ? job.overdue : overdue_; // not told: again at the next look
        overdueJob_.reset();
    }
}

/* 'R' twice a second while this loop runs and the worker answers (the channel's
 * thread knows; a request in flight within its deadline counts). A silent
 * worker stops the beat, and the launcher restarts both. */
int GuiSession::sendReadyHeartbeat() {
    tellOverdue();
    const bool canBeat = closing_ ? readySent_ : channel_.alive(nowMs_);
    workerSilent_ = !canBeat && readySent_;
    if (config_.readyFd < 0 || nowMs_ < heartbeatMs_ || !canBeat) {
        return 0;
    }
    if (write(config_.readyFd, "R", 1) != 1) {
        return -1;
    }
    readySent_ = true;
    heartbeatMs_ = nowMs_ + kHeartbeatMs;
    return 0;
}

void GuiSession::setStage(const char *stage) {
    guiStep(stage);
    guiStageWrite(config_.root, getpid(), stage);
}

void GuiSession::refreshShutdownHeartbeat() {
    if (config_.readyFd < 0 || !readySent_) {
        return;
    }
    const core::Result<uint64_t> now = core::monotonicMs();
    if (now.get()) {
        if (now.value() > nowMs_) {
            nowMs_ = now.value();
        }
        if (!updating_) {
            (void)plugin_.beat(nowMs_);
        }
    }
    (void)!write(config_.readyFd, "R", 1);
    heartbeatMs_ = nowMs_ + kHeartbeatMs;
}

void GuiSession::noteFailure(const char *step) {
    if (!failedAt_) {
        failedAt_ = step; // the first: what failed after it followed from it
    }
}

int GuiSession::failRun(const char *step) {
    noteFailure(step);
    return finishRun(1);
}

int GuiSession::finishRun(int result) {
    closing_ = true;
    setStage("closing.input");
    refreshShutdownHeartbeat();
    return result;
}

void GuiSession::closeSession() {
    if (closed_) {
        return;
    }
    closed_ = true;
    closing_ = true;
    refreshShutdownHeartbeat();
    endTouch();
    setStage("closing.gamepad");
    (void)gamepad_.stop(500);
    refreshShutdownHeartbeat();
    capture_.setOff();
    ui_.clearSecrets();
    if (inputFd_ >= 0) {
        close(inputFd_);
        inputFd_ = -1;
    }
    setStage("closing.panel");
    panel_.clear();
    display::endTools(); // a call that never ended does not outlive the GUI
    display::setWaitHook(NULL, NULL);
    setStage("closing.screen");
    volumeOsd_.stop();
    screen_.close();
    refreshShutdownHeartbeat();
    setStage("closing.files");
    if (!fileFinish(1000)) { // the order of the list, just changed
        nbt_logf("the menu's files: the disk is slow; not waited for");
    }
    refreshShutdownHeartbeat();
    setStage("closing.worker");
    channel_.stop();
    client_.close();
    // A status-1 exit says which step failed (crash-intake #32: "closing.done"
    // alone could be any of them; the phone's scrub keeps this line). A stop says
    // where it found the GUI: the launcher reads the stage after it stopped a GUI
    // whose heartbeat was lost, and one that had come back and closed left a bare
    // "closing.done" whatever had held it up (crash-intake #46).
    const char *stopped = guiStoppedIn();
    const char *step = stopped ? stopped : failedAt_;
    if (stopped) {
        nbt_logf("told to stop in %s", stopped);
        // No beat any more by design: the worker's silence, whatever this loop did then.
        step = workerSilent_ ? "worker.silent" : stopped;
    }
    // A picture that did not reach the screen: the call and its code too, or a report says only
    // that one failed (crash-intake #68).
    char reason[kGuiStageWord + 1] = "";
    if (!stopped && failedAt_) {
        guiStageWord(screen_.failure(), reason);
    }
    char done[kGuiStageMax + 1];
    if (step && snprintf(done, sizeof(done), "closing.done (%s)%s%s", step, *reason ? " " : "",
                         reason) > 0) {
        guiStageWrite(config_.root, getpid(), done);
        guiStep("closing.done");
    } else {
        setStage("closing.done");
    }
}

void GuiSession::beatWhileWaiting(void *session) {
    GuiSession *self = static_cast<GuiSession *>(session);
    const core::Result<uint64_t> now = core::monotonicMs();
    if (now.get() && now.value() > self->nowMs_) {
        self->nowMs_ = now.value(); // a failed beat is seen again by the loop
        if (!self->updating_) {
            (void)self->plugin_.beat(self->nowMs_);
        }
        (void)self->sendReadyHeartbeat();
    }
}

int GuiSession::waitInput() {
    fd_set readers;
    uint64_t waitMs = pacer_.waitMs(nowMs_, (!hidden_ || startShown()) && view_ != shown_);
    const uint64_t osdWait = volumeOsd_.nextWakeMs(nowMs_);
    if (osdWait > 0 && osdWait < waitMs) {
        waitMs = osdWait;
    }
    if (backHoldMs_ > 0 && !ui_.installing()) {
        const uint64_t target = backHoldMs_ + NBT_CAPTURE_ESCAPE_HOLD_MS;
        const uint64_t rem = nowMs_ < target ? target - nowMs_ : 1u;
        if (rem < waitMs) {
            waitMs = rem;
        }
    }
    struct timeval wait = {0, static_cast<suseconds_t>(waitMs * 1000u)};
    FD_ZERO(&readers);
    int highest = -1;
    if (inputFd_ >= 0) {
        FD_SET(inputFd_, &readers);
        highest = inputFd_;
    }
    const int gamepadFd = gamepad_.fd();
    if (gamepadFd >= 0) {
        FD_SET(gamepadFd, &readers);
        highest = gamepadFd > highest ? gamepadFd : highest;
    }
    const int volFd = volumeOsd_.volumeFd();
    if (volFd >= 0) {
        FD_SET(volFd, &readers);
        highest = volFd > highest ? volFd : highest;
    }
    const int touchFd = touchSocket_.fd();
    if (touchFd >= 0 && touchFd < FD_SETSIZE) {
        FD_SET(touchFd, &readers);
        highest = touchFd > highest ? touchFd : highest;
    }
    const int wake = channel_.wakeFd(); // a worker reply wakes the loop at once
    if (wake >= 0) {
        FD_SET(wake, &readers);
        highest = wake > highest ? wake : highest;
    }
    const int rc = select(highest + 1, &readers, NULL, NULL, &wait);
    return (rc < 0 && errno != EINTR) ? -1 : 0;
}

} // namespace gui
} // namespace nbt
