// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/menu_keys.hpp"
#include "nbt/gui/app_icons.hpp"
#include "nbt/gui/view_builder.hpp"

#include <string.h>

namespace nbt {
namespace gui {

void advanceHold(UiController &ui, uint64_t nowMs) {
    if (!ui.holding || ui.holdFired || ui.screen != Apps || ui.holdIndex >= ui.appCount ||
        ui.inputBusy() || nowMs < ui.holdMs || nowMs - ui.holdMs < kHoldMs) {
        return;
    }
    ui.holdFired = 1;
    ui.holding = 0;
    if (ui.appMenu.enabled() && ui.holdKey == KeySelect) {
        (void)ui.appMenu.pick(ui);
        return;
    }
    if (!ui.runs(ui.holdIndex) || ui.stopping) {
        return;
    }
    strcpy(ui.target, ui.apps[ui.holdIndex]);
    ui.faultStop = 0;
    ui.queued = R_STOP;
    ui.message[0] = 0; // its row says "stopping"; stopNote marks a stop from the menu
    textf(ui.stopNote, sizeof(ui.stopNote), T_STOPPING_APP, appDisplayName(ui.target));
}

namespace {
// "Stopping <app>" left from Settings: the row says it.
bool stopMessage(const UiController &ui) {
    return ui.stopNote[0] && !strcmp(ui.message, ui.stopNote);
}
} // namespace

const char *rowNote(const UiController &ui, size_t i) {
    const bool aimed = !strcmp(ui.target, ui.apps[i]);
    const bool stopping = aimed && (ui.stopping || ui.queued == R_STOP || ui.outstanding == R_STOP);
    const bool starting = aimed && (ui.queued == R_START || ui.outstanding == R_START);
    return stopping            ? text(T_ROW_STOPPING)
           : starting          ? text(T_ROW_STARTING)
           : ui.running[i]     ? (ui.appStatus[i][0] ? ui.appStatus[i] : text(T_RUNNING))
           : ui.service[i]     ? text(T_SERVICE_RUNNING)
           : ui.needsUpdate[i] ? text(T_NEEDS_UPDATE)
                               : NULL;
}

const char *menuNote(const UiController &ui) {
    if (ui.trialSinceMs) {
        return NULL;
    }
    if (ui.message[0] && !stopMessage(ui)) {
        return ui.message;
    }
    if (ui.notice[0]) {
        return ui.notice;
    }
    return ui.captureNote[0] && strcmp(ui.captureNote, ui.captureSeen) ? ui.captureNote : NULL;
}

void menuDialog(const UiController &ui, UiView &v) {
    const char *note = menuNote(ui);
    if (ui.screen == Restarting) {
        restartView(ui, v);
    } else if (ui.trialSinceMs && !ui.holding) { // a manager update being checked (setup_ui.hpp)
        const uint64_t spent = ui.clockMs > ui.trialSinceMs ? ui.clockMs - ui.trialSinceMs : 0;
        v.modal.shown = 1;
        textf(v.modal.title, sizeof(v.modal.title), T_UPDATING_MANAGER);
        textf(v.modal.text, sizeof(v.modal.text), T_CHECKING_MANAGER, ui.version);
        v.modal.progress =
            spent >= kAppHealthMs ? 99 : static_cast<int>(spent * 100u / kAppHealthMs);
    } else if (ui.holding && !ui.appMenu.enabled() && ui.holdIndex < ui.appCount &&
               ui.runs(ui.holdIndex) && ui.clockMs >= ui.holdMs &&
               ui.clockMs - ui.holdMs >= kHoldShowMs) {
        // Holding stops a running application (ui_input.cpp); nothing to show otherwise.
        const uint64_t held = ui.clockMs - ui.holdMs;
        v.modal.shown = 1;
        textf(v.modal.title, sizeof(v.modal.title), T_STOP_APP,
              appDisplayName(ui.apps[ui.holdIndex]));
        textf(v.modal.text, sizeof(v.modal.text), T_KEEP_HOLDING);
        v.modal.progress = held >= kHoldMs ? 100 : static_cast<int>(held * 100u / kHoldMs);
    } else if (note) {
        v.modal.shown = 1;
        ViewBuilder::formatText(v.modal.title, sizeof(v.modal.title), "NBT App Manager");
        ViewBuilder::formatText(v.modal.text, sizeof(v.modal.text), "%s", note);
        ViewBuilder::formatText(v.modal.items[0], sizeof(v.modal.items[0]), "%s", text(T_OK));
        v.modal.itemCount = 1;
    }
}

void closeMenuNote(UiController &ui) {
    if (ui.message[0] && !stopMessage(ui)) {
        ui.message[0] = 0;
    } else if (ui.notice[0]) {
        ui.notice[0] = 0;
    } else {
        memcpy(ui.captureSeen, ui.captureNote, sizeof(ui.captureSeen));
    }
}

int optionKey(UiController &ui) {
    if (ui.screen != Apps || ui.inputBusy() || ui.stopping) {
        return 0;
    }
    ui.holding = 0;
    ui.message[0] = 0;
    const size_t app = ui.appMenu.appAt(ui.focus, ui.appCount);
    strcpy(ui.settingsApp, app < ui.appCount ? ui.apps[app] : "manager");
    ui.queued = R_SETTINGS;
    return 1;
}

} // namespace gui
} // namespace nbt
