// SPDX-License-Identifier: MPL-2.0
/* The application on the panel when iDrive takes the screen (NAV, MENU,
 * OPTION, a call): the GUI asks its host to pause it (SIGUSR2). The host
 * stops it, continues it on the next show and stops it after 2 minutes
 * (nbt/process/app_pause.hpp). The plugin brings it back once what took the
 * screen has passed (nbt/gui/app_return.hpp): the GUI names it there. */
#include "nbt/app_host.h"
#include "nbt/core/system.hpp"
#include "nbt/display/layer_manager.hpp"
#include "nbt/fs.h"
#include "nbt/gui/app_return.hpp"
#include "nbt/gui/brief_aside.hpp"
#include "nbt/gui/gui_session.hpp"
#include "nbt/gui/shortcut_record.hpp"
#include "nbt/log.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

namespace nbt {
namespace gui {
namespace {

// The worker answers START within a fraction of a second.
const uint64_t kStartingMs = 1500;
#if NBT_WAL_DISPLAY
// iDrive takes the screen for a MENU it answers well within this.
const uint64_t kMenuMs = 1500;
#endif

} // namespace

bool GuiSession::pauseShownApp(bool toReturn, bool *paused) {
    if (paused) {
        *paused = false;
    }
    if (!panel_.active(display::kAppSurface) || !ui_.target[0]) {
        return true;
    }
    nbt_fs fs;
    char error[128];
    if (!config_.root || nbt_fs_init(&fs, config_.root, error, sizeof(error))) {
        nbt_logf("cannot pause %s: no managed root", ui_.target);
        return true;
    }
    // Ended a moment ago, before the worker's next answer says so.
    if (!nbt_app_host_pid(&fs, ui_.target)) {
        nbt_logf("%s has ended: nothing to pause", ui_.target);
        return false;
    }
    errno = 0;
    if (nbt_app_host_signal(&fs, ui_.target, SIGUSR2)) {
        nbt_logf("cannot pause %s (errno %d)", ui_.target, errno);
        return true;
    }
    if (paused) {
        *paused = true;
    }
    nbt_logf("%s paused while iDrive is shown; stopped after 2 minutes", ui_.target);
    if (!toReturn) {
        return true;
    }
    ShortcutRecord record;
    memset(&record, 0, sizeof(record));
    record.ms = nowMs_;
    record.word = ShortcutStart;
    snprintf(record.app, sizeof(record.app), "%s", ui_.target);
    if (!shortcutRecordWrite(appReturnPath(), record)) {
        nbt_logf("cannot note %s to come back (errno %d)", ui_.target, errno);
    }
    return true;
}

// Kept for a short iDrive display (nbt/gui/brief_aside.hpp): the GUI and the
// worker go on, the application paused (its host), the panel back with iDrive
// (as for an installation), touch and the controller with iDrive.
void GuiSession::keep() {
    snprintf(keptApp_, sizeof(keptApp_), "%s", ui_.target);
    keptMs_ = nowMs_;
}
// iDrive gave the blank state back: the worker's show continues the paused
// application (as front() does on close), with no "Starting" screen. One that
// ended while kept is not started again: the list, as front() does.
int GuiSession::resumeKept() {
    const uint64_t ms = nowMs_ > keptMs_ ? nowMs_ - keptMs_ : 0;
    char app[sizeof(keptApp_)];
    snprintf(app, sizeof(app), "%s", keptApp_);
    keptApp_[0] = 0;
    nbt_fs fs;
    char error[128];
    if (config_.root && !nbt_fs_init(&fs, config_.root, error, sizeof(error)) &&
        !nbt_app_host_pid(&fs, app)) {
        nbt_logf("iDrive signal show; %s ended while aside: the list", app);
        return showManager();
    }
    nbt_logf("iDrive signal show; %s resumed after %llu.%u s aside", app,
             static_cast<unsigned long long>(ms / 1000u), static_cast<unsigned>(ms % 1000u / 100u));
    snprintf(ui_.target, sizeof(ui_.target), "%s", app);
    snprintf(resuming_, sizeof(resuming_), "%s", app);
    ui_.message[0] = 0;
    ui_.queued = R_START; // running: shown again (the worker's show)
    return 0;
}
// The worker answered the resume's start without handing the panel back (ERR
// quarantined, ...): the list, saying why, not an empty screen.
void GuiSession::resumeAnswered() {
    if (!resuming_[0] || ui_.queued == R_START || ui_.outstanding == R_START || ui_.handover) {
        return;
    }
    if (!panel_.active(display::kAppSurface) && hidden_) {
        nbt_logf("%s not resumed: the list", resuming_);
        (void)showManager();
    }
    resuming_[0] = 0;
}
// The plugin's resume or aside never came: closed as before.
void GuiSession::keptTooLong(bool &shouldExit) {
    if (!keptApp_[0] || ui_.installing() || nowMs_ < keptMs_ || nowMs_ - keptMs_ < kBriefGuiMs) {
        return;
    }
    nbt_logf("%s kept %llu s with no word from iDrive; closing", keptApp_,
             static_cast<unsigned long long>(kBriefGuiMs / 1000u));
    keptApp_[0] = 0;
    exitReason_ = "iDrive did not give the screen back";
    shouldExit = true;
}

/* MENU over an application is iDrive's: it takes the screen, and the plugin sends the manager
 * aside. NBT's iDrive, held on the entry's state, does not take one now and then (1 in 12, the
 * simulator): the manager then closes by itself, and the plugin hands iDrive its list. */
#if NBT_WAL_DISPLAY
void GuiSession::leaveAppOnMenu() {
    if (!panel_.active(display::kAppSurface)) {
        menuMs_ = 0;
        return;
    }
    if (ui_.ignoredMenu && !menuMs_) {
        menuMs_ = nowMs_;
    }
    if (!menuMs_ || nowMs_ - menuMs_ < kMenuMs) {
        return;
    }
    menuMs_ = 0;
    nbt_logf("menu over %s not taken by iDrive; closing", ui_.target);
    (void)pauseShownApp();
    ui_.exitRequested = 1;
}
#endif

/* MENU (or iDrive) closed the manager between its START and the application's
 * place on the panel: nobody would see it, nor pause it. Its host is asked to,
 * as above; one that still starts is paused once it is ready. */
void GuiSession::pauseStartingApp() {
    nbt_fs fs;
    char error[128];
    if ((ui_.outstanding != R_START && !ui_.handover) || !config_.root ||
        nbt_fs_init(&fs, config_.root, error, sizeof(error))) {
        return;
    }
    const core::Result<uint64_t> start = core::monotonicMs();
    const struct timespec step = {0, 10 * 1000000L};
    for (;;) {
        beatWhileWaiting(this);
        if (ui_.outstanding == R_START) {
            ui_.pump(channel_); // only its answer: one request at a time
        }
        if (ui_.outstanding != R_START) {
            if (!ui_.handover) {
                return; // refused, or it runs without the panel
            }
            if (nbt_app_host_pid(&fs, ui_.target) > 0 &&
                !nbt_app_host_signal(&fs, ui_.target, SIGUSR2)) {
                nbt_logf("%s paused: the manager closed as it started", ui_.target);
                return;
            }
        }
        const core::Result<uint64_t> now = core::monotonicMs();
        if (!start.get() || !now.get() || now.value() - start.value() >= kStartingMs) {
            nbt_logf("%s may run unseen: not paused (errno %d)", ui_.target, errno);
            return;
        }
        (void)nanosleep(&step, NULL);
    }
}

} // namespace gui
} // namespace nbt
