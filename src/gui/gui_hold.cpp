// SPDX-License-Identifier: MPL-2.0
/* The GUI session and the plugin's hold on iDrive: its show and aside
 * signals, the panel handed to an application, and the hand-over to the next
 * GUI around a manager update (src/launcher/update_handover.cpp). */
#include "nbt/core/system.hpp"
#include "nbt/display/layer_manager.hpp"
#include "nbt/gui/brief_aside.hpp"
#include "nbt/gui/gui_session.hpp"
#include "nbt/gui/ui_renderer.hpp"
#include "nbt/log.h"
#include "nbt/most_input.h"
#include "nbt/platform/unit.hpp"
#include "nbt/process/touch_channel.hpp"

#include <errno.h>
#include <stdio.h>
#include <unistd.h>

namespace nbt {
namespace gui {

int GuiSession::pollHoldSignal(bool &shouldExit) {
    shouldExit = false;
    HoldSignal signal = SignalShow;
    if (!plugin_.next(signal)) {
        keptTooLong(shouldExit);
        return 0;
    }
    if (signal == SignalFront) {
        return front();
    }
    const bool app = panel_.active(display::kAppSurface) && ui_.target[0];
    const AsideStep step =
        asideStep(signal, keepPath_[0] ? holdKeepRead(keepPath_, plugin_.sequence()) : KeepNone,
                  ui_.installing(), app, keptApp_[0] != 0);
    if (step == StepResume) {
        return resumeKept();
    }
    if (step == StepNothing) {
        nbt_logf("iDrive signal show to resume; nothing kept");
        return 0;
    }
    const bool show = signal == SignalShow;
    bool closing = step == StepClose;
    // What iDrive took the screen from, and since when (with the plugin's
    // "focus lost" line, nbt/gui/focus_loss.hpp).
    char front[sizeof(ui_.target) + 48] = "";
    if (!show && (app || panel_.active(display::kManagerSurface))) {
        const uint64_t ms = nowMs_ > panel_.placedMs() ? nowMs_ - panel_.placedMs() : 0;
        snprintf(front, sizeof(front), "; %s on the panel for %llu.%u s",
                 app ? ui_.target : "the manager", static_cast<unsigned long long>(ms / 1000u),
                 static_cast<unsigned>(ms % 1000u / 100u));
    }
    nbt_logf("iDrive signal %s%s%s",
             show                    ? "show"
             : signal == SignalPause ? "pause"
                                     : "aside",
             front,
             closing ? "; closing" : (step == StepKeep ? "; kept for iDrive's short display" : ""));
    if (!show) {
        endTouch();
        capture_.setOff();
        if (signal == SignalPause && panel_.active(display::kAppSurface)) {
            return 0; // the Manager already gave the panel to an application
        }
        if (signal == SignalAside) {
            nbt_most_input_log_recent("iDrive took the screen");
            bool paused = false;
            (void)pauseShownApp(true, &paused);
            if (step == StepKeep && paused) {
                keep();
            } else if (step == StepKeep) {
                closing = true; // not paused: closed as before
            }
        }
    }
    if (closing) {
        exitReason_ = "iDrive left the manager";
        shouldExit = true;
        return 0;
    }
    if (!show) {
        panel_.clear();
        hidden_ = true;
#if NBT_WAL_DISPLAY
        shownBare_ = false;
#endif
        return screen_.setVisible(false).ok() ? 0 : -1;
    }
    keptApp_[0] = 0; // the driver or the phone opened the manager: its list
    return hidden_ && !panel_.active(display::kAppSurface) ? showManager() : 0;
}
// Kept for a short iDrive display: the GUI and the worker go on, the
// application paused (its host), the panel back with iDrive (as for an
// installation), touch and the controller with iDrive.
void GuiSession::keep() {
    snprintf(keptApp_, sizeof(keptApp_), "%s", ui_.target);
    keptMs_ = nowMs_;
}
// iDrive gave the blank state back: the worker's show continues the paused
// application (as front() does on close), with no "Starting" screen.
int GuiSession::resumeKept() {
    const uint64_t ms = nowMs_ > keptMs_ ? nowMs_ - keptMs_ : 0;
    nbt_logf("iDrive signal show; %s resumed after %llu.%u s aside", keptApp_,
             static_cast<unsigned long long>(ms / 1000u), static_cast<unsigned>(ms % 1000u / 100u));
    snprintf(ui_.target, sizeof(ui_.target), "%s", keptApp_);
    keptApp_[0] = 0;
    ui_.message[0] = 0;
    ui_.queued = R_START; // running: shown again (the worker's show)
    return 0;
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
// The phone asked for the manager while it runs: one that handed the panel to
// an application takes it back, the application paused as when iDrive takes
// the screen, and hands it back when the driver closes the manager (wantsExit).
int GuiSession::front() {
    const bool app = panel_.active(display::kAppSurface) && ui_.target[0];
    nbt_logf("iDrive signal front (the phone)%s%s", app ? "; in front of " : "",
             app ? ui_.target : "");
    if (!app) {
        return hidden_ ? showManager() : 0;
    }
    if (pauseShownApp()) { // one that has just ended is not started again
        snprintf(frontApp_, sizeof(frontApp_), "%s", ui_.target);
    }
    return showManager();
}
bool GuiSession::wantsExit() {
    if (!ui_.wantsExit() || !frontApp_[0]) {
        return ui_.wantsExit();
    }
    nbt_logf("closed in front of %s: the panel goes back to it", frontApp_);
    snprintf(ui_.target, sizeof(ui_.target), "%s", frontApp_);
    frontApp_[0] = 0;
    ui_.exitRequested = 0;
    ui_.message[0] = 0;
    ui_.queued = R_START; // running: shown again (the worker's show), as chosen in the list
    return false;
}
// A started application's wait ("Starting <app>...") goes on moving on the
// manager's surface, which keeps the panel until the application's is made.
bool GuiSession::startShown() const {
    return hidden_ && ui_.launching[0] && panel_.surface() == display::kAppSurface &&
           panel_.active(display::kAppSurface) && !panel_.onPanel(display::kAppSurface);
}
// The window's first frame; none when the original NBT's car screen is not used (turned off,
// or it failed: the log says why): the GUI runs on for the worker, the phone and the update's
// health check.
int GuiSession::firstFrame() {
    if (screen_.headless()) {
        nbt_logf("no window: this unit's screen (%s) is not used; running without one",
                 platform::unit().platform);
        return 0;
    }
    nbt_logf("panel %ux%u, the menu drawn at %ux%u", static_cast<unsigned>(screen_.targetWidth()),
             static_cast<unsigned>(screen_.targetHeight()),
             static_cast<unsigned>(screen_.frame().width),
             static_cast<unsigned>(screen_.frame().height));
    shown_.setLoadingMessage(text(T_STARTING));
    UiRenderer::invalidate(); // a new frame: drawn whole
    if (drawUi(shown_)) {     // the first post makes LayerManager create the surface
        nbt_logf("first frame failed");
        noteFailure("start.frame");
        return -1;
    }
#if NBT_WAL_DISPLAY
    if (display::walScreen()) { // no window of its own there: over the menu's frames
        volumeOsd_.startOver(screen_);
    } else
#endif
    {
        (void)volumeOsd_.start(static_cast<int>(screen_.targetWidth()),
                               static_cast<int>(screen_.targetHeight()));
    }
    // Hidden, input ignored, until the plugin says iDrive is held on its
    // inert state: never over iDrive's menus, the camera or a warning.
    nbt_logf("window ready; shown once iDrive holds its focus");
    return 0;
}
#if NBT_WAL_DISPLAY
// Shown with no window (the original NBT's screen off or failed): the plugin holds iDrive on the
// entry's state, which takes BACK from iDrive, and nothing shows the driver a way out before
// the idle time. BACK closes the manager, the plugin then returns iDrive to its list; not while
// a phone or an application uses the manager. MENU leaves it as with a window (home()): iDrive
// on that state ignores MENU at times (the HU_NBT emulator: 2 presses of 6), and the manager
// must not stay held when it does not.
void GuiSession::closeBare() {
    const bool back = ui_.ignoredBack, menu = ui_.ignoredMenu;
    ui_.ignoredBack = ui_.ignoredMenu = false;
    if (!shownBare_ || panel_.active(display::kAppSurface)) {
        return;
    }
    if (menu && ui_.home()) {
        nbt_logf("menu with no window: closing");
    } else if (back && ui_.phoneLink != PhoneLinkWifi && ui_.phoneLink != PhoneLinkUsb &&
               !ui_.phoneBusy && !ui_.updating() && !ui_.installing()) {
        nbt_logf("back with no window: closing");
        ui_.exitRequested = 1;
    }
}
#endif
int GuiSession::showManager() {
    if (screen_.headless()) { // nothing to show: open for the phone as a shown manager is
        nbt_logf("iDrive shows the manager; no window on this unit yet");
#if NBT_WAL_DISPLAY
        shownBare_ = true;
#endif
        deadlineMs_ = deadlineMs_ < nowMs_ + kIdleMs ? nowMs_ + kIdleMs : deadlineMs_;
        return 0;
    }
    endAppTouch();
    ui_.launching[0] = 0; // the list, not a start's wait
    if (ui_.view(view_).ok()) {
        UiRenderer::prepare(view_, nowMs_);
        shown_ = view_;
    }
    if (drawUi(shown_) || !screen_.setVisible(true).ok()) {
        return -1;
    }
    hidden_ = false;
    panel_.place(display::kManagerSurface, nowMs_);
    if (deadlineMs_ < nowMs_ + kIdleMs) {
        deadlineMs_ = nowMs_ + kIdleMs;
    }
    return 0;
}
void GuiSession::handOver() {
    nbt_logf("handing the panel to %s", ui_.target);
    ui_.holdTarget[0] = 0;
    endAppTouch();
    // Its host opens the touch channel as it starts the application, after
    // the worker's answer that brought us here: connected by serviceTouch.
    snprintf(touchTarget_, sizeof(touchTarget_), "%s", ui_.target);
    touchSinceMs_ = touchConnectMs_ = nowMs_;
    connectAppTouch();
    panel_.place(display::kAppSurface, nowMs_);
    (void)screen_.setVisible(false);
    hidden_ = true;
}

// After a manager update the launcher kept iDrive held for this GUI: the
// plugin's "show" was for the GUI before, and no new one comes.
int GuiSession::showHandedOver() {
    if (!config_.handover || !plugin_.shownAtStart()) {
        return 0;
    }
    nbt_logf("started after the manager update; shown at once");
    return showManager();
}

// An approved manager update: the launcher starts it once this GUI ends.
bool GuiSession::endForUpdate() {
    if (config_.readyFd < 0 || !ui_.managerRestartDue(nowMs_)) {
        return false;
    }
    exitReason_ = "the manager update starts";
    updating_ = true;
    handLivenessToLauncher();
    return true;
}

void GuiSession::handLivenessToLauncher() {
    const core::Result<uint64_t> now = core::monotonicMs();
    if (!now.get() || !plugin_.handTo(getppid(), now.value())) {
        nbt_logf("liveness not handed to the launcher (errno %d)", errno);
    }
}

} // namespace gui
} // namespace nbt
