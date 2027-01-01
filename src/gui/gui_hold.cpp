// SPDX-License-Identifier: MPL-2.0
/* The GUI session and the plugin's hold on iDrive: its show and aside
 * signals, the panel handed to an application, and the hand-over to the next
 * GUI around a manager update (src/launcher/update_handover.cpp). */
#include "nbt/core/system.hpp"
#include "nbt/display/layer_manager.hpp"
#include "nbt/gui/gui_session.hpp"
#include "nbt/gui/gui_stage.hpp"
#include "nbt/gui/phone_wake.hpp"
#include "nbt/gui/restart_ui.hpp"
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
        return 0;
    }
    if (signal == SignalFront) {
        return front();
    }
    const bool show = signal == SignalShow;
    const bool closing = signal == SignalAside && !ui_.installing();
    // What iDrive took the screen from, and since when (with the plugin's
    // "focus lost" line, nbt/gui/focus_loss.hpp).
    char front[sizeof(ui_.target) + 48] = "";
    const bool app = panel_.active(display::kAppSurface) && ui_.target[0];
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
             front, closing ? "; closing" : "");
    if (!show) {
        endTouch();
        capture_.setOff();
        if (signal == SignalPause && panel_.active(display::kAppSurface)) {
            return 0; // the Manager already gave the panel to an application
        }
        if (signal == SignalAside) {
            nbt_most_input_log_recent("iDrive took the screen");
            (void)pauseShownApp(true);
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
    if (panel_.active(display::kAppSurface)) {
        // The pause before ended the application's touch (endTouch) and left it
        // the panel: its channel again, or its touches stay dropped.
        if (ui_.target[0] && !touchTarget_[0]) {
            beginAppTouch();
        }
        return 0;
    }
    return hidden_ ? showManager() : 0;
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
#if NBT_WAL_DISPLAY
    if (panel_.surface() == display::kAppSurface) {
        screen_.afterApp();
    }
#endif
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
    beginAppTouch();
    panel_.place(display::kAppSurface, nowMs_);
    (void)screen_.setVisible(false);
    hidden_ = true;
}

// After a manager update, or for a menu that lost its worker, the launcher kept iDrive held: the
// plugin's "show" was for the GUI before, and no new one comes.
int GuiSession::showHandedOver() {
    if (!config_.handover || !plugin_.shownAtStart()) {
        return 0;
    }
    nbt_logf("started after %s; shown at once",
             config_.handover == '2' ? "a lost worker" : "the manager update");
    return showManager();
}

// An approved manager update: the launcher starts it once this GUI ends.
bool GuiSession::endForUpdate() {
    if (ui_.screen == Restarting && ui_.restart.dueMs && flagRecordTake(updateToldPath())) {
        nbt_logf("the phone knows the update starts");
        restartTold(ui_, nowMs_);
    }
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

/* On the display deadline's thread, the loop's being stuck in `call`. With the menu on the screen
 * iDrive stays held and the next GUI shows itself, as after a lost worker: the driver of manager
 * #21 was left in iDrive, with a new menu nobody saw. */
void GuiSession::displayHung(void *session, const char *call) {
    GuiSession &self = *static_cast<GuiSession *>(session);
    if (self.config_.readyFd >= 0 && !self.hidden_ && !self.closing_ &&
        self.panel_.active(display::kManagerSurface)) {
        self.handLivenessToLauncher();
    }
    char stage[33]; // as guiStageWrite() takes them: no spaces
    snprintf(stage, sizeof(stage), "display.%s", call);
    for (char *c = stage; *c; ++c) {
        *c = *c == ' ' ? '-' : *c;
    }
    guiStageWrite(self.config_.root, getpid(), stage);
}

} // namespace gui
} // namespace nbt
