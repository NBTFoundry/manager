// SPDX-License-Identifier: MPL-2.0
/* The panel: the manager's surface or an application's it shows (surface
 * 1291), the 5 s BACK escape, and the manager closing for an application the
 * driver chose that holds iDrive itself (capabilities `hold` and `panel`: its
 * host composes the layer, src/process/held_panel.cpp). */
#include "nbt/bridge_hold.h"
#include "nbt/capture/protocol.h"
#include "nbt/display/layer_manager.hpp"
#include "nbt/gui/gui_session.hpp"
#include "nbt/gui/gui_stage.hpp"
#include "nbt/gui/hmi_hold.hpp"
#include "nbt/log.h"
#include "nbt/most_input.h"

#include <stdlib.h>
#include <string.h>

namespace nbt {
namespace gui {

static const uint64_t kEscapeHoldMs = NBT_CAPTURE_ESCAPE_HOLD_MS;

// START answered a plain OK for it (`holdTarget`). Once its hold begins the
// manager closes, as when any other surface takes the panel: the plugin then
// holds iDrive for the application (AppHold), which gets the screen at once
// instead of waiting behind the manager (0.23.0 in the car: until MENU). Not
// during an installation or a pairing: it waits until they end.
void GuiSession::serviceHeldApp(bool &shouldExit) {
    if (!ui_.holdTarget[0] || hidden_ || ui_.updating() ||
        !panel_.onPanel(display::kManagerSurface)) {
        return;
    }
    const char *relay = kAppHoldRelayPath;
#ifdef NBT_TESTING
    relay = getenv("NBT_TEST_HOLD_RELAY") ? getenv("NBT_TEST_HOLD_RELAY") : relay;
#endif
    AppRequest request;
    if (!appHoldRelayRead(relay, nowMs_, request) || request.word != NBT_HOLD_HOLD ||
        strcmp(request.app, ui_.holdTarget)) {
        return;
    }
    nbt_logf("%s holds iDrive; the manager closes for it", request.app);
    ui_.holdTarget[0] = 0;
    exitReason_ = "the application chosen holds iDrive";
    shouldExit = true;
}

int GuiSession::servicePanel(bool &shouldExit) {
    guiStep("run.panel");
    serviceHeldApp(shouldExit);
    if (shouldExit) {
        return 0;
    }
    const display::Placement::State state = panel_.service(nowMs_);
    guiStep("run.volume");
    volumeOsd_.service(nowMs_, panel_);
    guiStep("run.panel");
    const bool failed = state == display::Placement::Failed;
    const bool lost = failed || state == display::Placement::Lost;
    const bool panelConfirmed =
        panel_.onPanel(display::kManagerSurface) || panel_.onPanel(display::kAppSurface);
    if (panelConfirmed && !lost && !ui_.installing() && nbt_most_input_back_key_held()) {
        if (!backHoldMs_) {
            backHoldMs_ = nowMs_ ? nowMs_ : 1u;
        } else if (nowMs_ >= backHoldMs_ + kEscapeHoldMs) {
            backHoldMs_ = 0;
            capture_.latchEscape();
            setStage("running.escape");
            if (ui_.target[0] && (panel_.active(display::kAppSurface) || ui_.appRun)) {
                nbt_logf("forced escape from %s; stopping", ui_.target);
                ui_.abortApp(T_STOPPING_APP);
                flushEscapeStop(channel_, ui_, &GuiSession::beatWhileWaiting, this);
            } else {
                nbt_logf("forced escape; closing");
            }
            exitReason_ = "forced escape";
            shouldExit = true;
            return 0;
        }
    } else {
        backHoldMs_ = 0;
    }
    const bool ended = ui_.takeAppEnded();
    if (panel_.surface() == display::kAppSurface && (ended || lost)) {
        nbt_logf("%s %s; the manager is shown again", ui_.target,
                 failed ? "did not appear" : (lost ? "left the panel" : "ended"));
        if (failed) {
            ui_.abortApp(T_APP_NOT_SHOWN);
        }
        return showManager();
    }
    if (!lost) {
        capture_.sync(inputFd_ >= 0 && panelConfirmed, nowMs_);
        // The note reaches the list through gatherStatus.
        (void)captureWatch_.poll(config_.diagPath, capture_.generation(),
                                 inputFd_ >= 0 && panelConfirmed, nowMs_);
        return 0;
    }
    capture_.setOff();
    if (!ui_.installing()) {
        exitReason_ =
            failed ? "the manager could not take the panel" : "another surface took the panel";
        shouldExit = true;
        return 0;
    }
    panel_.clear();
    hidden_ = true;
    return screen_.setVisible(false).ok() ? 0 : -1;
}

} // namespace gui
} // namespace nbt
