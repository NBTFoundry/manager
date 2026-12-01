// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/restart_ui.hpp"

#include "nbt/gui/text.hpp"
#include "nbt/gui/ui_controller.hpp"
#include "nbt/gui/view_builder.hpp"
#include "nbt/log.h"

#include <string.h>

namespace nbt {
namespace gui {
namespace {

void begin(UiController &ui, TextId title, const char *detail, uint64_t dueMs, int resultKind) {
    char copy[sizeof(ui.detail)];
    ViewBuilder::formatText(copy, sizeof(copy), "%s", detail); // it may be ui.detail itself
    const uint64_t now = ui.clockMs ? ui.clockMs : 1;
    ui.go(Restarting);
    ui.message[0] = 0;
    memcpy(ui.detail, copy, sizeof(ui.detail));
    RestartState &r = ui.restart;
    r.sinceMs = now;
    r.dueMs = dueMs;
    r.giveUpMs = (dueMs ? dueMs : now) + kRestartGiveUpMs;
    r.title = title;
    r.resultKind = resultKind;
}

} // namespace

void restartForUpdate(UiController &ui, const char *detail) {
    begin(ui, T_UPDATING_MANAGER, detail, (ui.clockMs ? ui.clockMs : 1) + kManagerRestartMs, 0);
}

void restartHeadUnit(UiController &ui, int resultKind) {
    begin(ui, T_RESTARTING, text(T_WHOLE_SYSTEM_RESTARTS), 0, resultKind);
}

void restartPoll(UiController &ui, uint64_t nowMs) {
    RestartState &r = ui.restart;
    if (ui.screen != Restarting || nowMs < r.giveUpMs) {
        return;
    }
    nbt_logf("restart: still here after %u s; the result screen instead", kRestartGiveUpMs / 1000u);
    r.sinceMs = 0;
    if (r.dueMs) { // dueMs stays: the GUI still ends for the update once it can
        char detail[sizeof(ui.detail)];
        memcpy(detail, ui.detail, sizeof(detail));
        ui.showResult(text(T_UPDATE_READY), detail);
    } else {
        ui.showResult(text(T_CANNOT_RESTART), text(T_SWITCH_OFF_ON), r.resultKind);
    }
}

void restartView(const UiController &ui, UiView &v) {
    const RestartState &r = ui.restart;
    memset(&v.modal, 0, sizeof(v.modal));
    v.modal.shown = 1;
    textf(v.modal.title, sizeof(v.modal.title), static_cast<TextId>(r.title));
    ViewBuilder::formatText(v.modal.text, sizeof(v.modal.text), "%s", ui.detail);
    v.modal.progress = -1;
    if (r.dueMs > r.sinceMs) { // the update: filled as its moment comes
        const uint64_t spent = ui.clockMs > r.sinceMs ? ui.clockMs - r.sinceMs : 0;
        const uint64_t span = r.dueMs - r.sinceMs;
        v.modal.progress = spent >= span ? 100 : static_cast<int>(spent * 100u / span);
    }
    v.busy = 1;
}

} // namespace gui
} // namespace nbt
