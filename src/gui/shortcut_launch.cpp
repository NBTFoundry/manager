// SPDX-License-Identifier: MPL-2.0
/* An application starting, from the list or by an App shortcut (shortcut_ui.hpp,
 * shortcutStartPoll): its icon, "Starting <app>..." and a spinner while the
 * list loads and the start runs. */
#include "nbt/gui/app_icons.hpp"
#include "nbt/gui/shortcut_record.hpp"
#include "nbt/gui/shortcut_ui.hpp"
#include "nbt/gui/view_builder.hpp"
#include "nbt/log.h"
#include "nbt/model/plugin_texts.hpp"
#include <stdio.h>
namespace nbt {
namespace gui {
namespace {

// Its spinner: a step of kSpinStep degrees each kSpinStepMs, a turn a second.
const int kSpinStep = 18;
const uint64_t kSpinStepMs = 50;

// "Starting <app>..." for a record that starts one, from now on.
void launch(UiController &ui, const ShortcutRecord &record, uint64_t nowMs) {
    if (record.word != ShortcutStart || ui.launching[0]) {
        return;
    }
    snprintf(ui.launching, sizeof(ui.launching), "%s", record.app);
    ui.launchSinceMs = ui.launchMs = nowMs;
}

} // namespace

bool shortcutLaunchView(const UiController &ui, UiView &v) {
    if (!ui.launching[0] || (ui.screen != Loading && ui.screen != Apps) ||
        ui.launchMs < ui.launchSinceMs) { // a start from the list: not for one that answers at once
        return false;
    }
    char app[kIdMax + 1], line[kTextMax + 1];
    v.waitIcon = appIcon(ui.launching);
    v.depth = 1;
    if (v.waitIcon && appIconName(v.waitIcon)[0]) {
        snprintf(app, sizeof(app), "%s", appIconName(v.waitIcon));
    } else {
        model::pluginTextsName(ui.launching, app, sizeof(app));
    }
    textf(line, sizeof(line), T_STARTING_APP, app);
    ViewBuilder::formatText(v.title, sizeof(v.title), "NBT App Manager %s", ui.version);
    ViewBuilder::formatText(v.lines[v.lineCount++], sizeof(v.lines[0]), "%s...", line);
    v.busy = 0; // the spinner says it
    v.spinner = 1;
    const uint64_t spent = ui.launchMs > ui.launchSinceMs ? ui.launchMs - ui.launchSinceMs : 0;
    v.spinAngle = static_cast<int>(spent / kSpinStepMs % (360 / kSpinStep)) * kSpinStep;
    return true;
}

void shortcutStartPoll(UiController &ui, uint64_t nowMs, const char *path) {
    static uint64_t nextMs = 0;
    if (ui.wantsExit()) {
        return; // closing: what it started now would run unseen
    }
    if (ui.launching[0]) {
        ui.launchMs = nowMs;
        if ((ui.screen != Loading && ui.screen != Apps) ||
            nowMs > ui.launchSinceMs + kShortcutFreshMs) { // the record is stale too
            ui.launching[0] = 0; // never stuck on it: the list, or where it went
        }
    }
    // While the list loads, the record only says what starts; on the list it
    // starts, at once when its screen shows.
    const bool peek = ui.screen == Loading && !ui.launching[0];
    const bool take = ui.screen == Apps && !ui.queued && !ui.inputBusy() && !ui.stopping;
    if (take && ui.launching[0] && (ui.handover || ui.appRun)) {
        return; // started: its wait shows until its picture does
    }
    if ((!peek && !take) || (nowMs < nextMs && !(take && ui.launching[0]))) {
        return;
    }
    nextMs = nowMs + 300;
    ShortcutRecord record;
    if (!shortcutRecordRead(path, record) || !shortcutRecordDue(record, 0, nowMs)) {
        // No start under way: the list. One handed the panel keeps its wait.
        ui.launching[0] = take && !ui.handover && !ui.appRun ? 0 : ui.launching[0];
        return;
    }
    if (peek || record.word != ShortcutStart) {
        launch(ui, record, nowMs);
        return;
    }
    const bool start = ui.appIndex(record.app) < ui.appCount;
    record.word = ShortcutTaken;
    if (!shortcutRecordWrite(path, record) || !start) {
        ui.launching[0] = 0;
        return;
    }
    snprintf(ui.target, sizeof(ui.target), "%s", record.app);
    nbt_logf("App shortcut: starting %s", ui.target);
    launch(ui, record, nowMs);
    ui.queued = R_START;
    ui.message[0] = 0; // its row says "starting"
}

} // namespace gui
} // namespace nbt
