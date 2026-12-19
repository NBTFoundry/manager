// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/app_icons.hpp"
#include "nbt/gui/selftest_ui.hpp"
#include "nbt/gui/ui_controller.hpp"
#include "nbt/gui/view_builder.hpp"
#include "nbt/log.h"

#include <string.h>

namespace nbt {
namespace gui {

void UiController::showToast(const char *msg) {
    if (!msg || !msg[0]) {
        toastText[0] = 0;
        toastUntilMs = 0;
        return;
    }
    ViewBuilder::formatText(toastText, sizeof(toastText), "%s", msg);
    toastUntilMs = clockMs <= UINT64_MAX - kToastMs ? clockMs + kToastMs : UINT64_MAX;
}

bool UiController::resultCanLaunch() const {
    return screen == Result && !resultKind && status.state == W_INSTALLED && review.app[0] &&
           strcmp(review.app, "manager") && !review.batchTotal &&
           !(review.runTotal && review.runIndex < review.runTotal);
}

void UiController::resetTransientState() {
    toastText[0] = 0;
    toastUntilMs = 0;
    themeDirty = false;
    resetOrderConfirm = false;
    resetOrderFocus = 0;
}

void UiController::noteSettingSaved() {
    if (!managerSettings() || settingIndex >= settings.count) {
        return;
    }
    const char *key = settings.items[settingIndex].key;
    if (!strcmp(key, "theme") || !strcmp(key, "motion")) {
        themeDirty = true;
    }
}

void UiController::logChanges() {
    if (screen != loggedScreen) {
        nbt_logf("screen %s -> %s%s%s", screenName(loggedScreen), screenName(screen),
                 message[0] ? ": " : "", message);
        loggedScreen = screen;
    }
    if (screen == Pairing && connected != loggedConnected) {
        nbt_logf(connected ? "paired phone upload received" : "pairing started");
        loggedConnected = connected;
    } else if (screen != Pairing) {
        loggedConnected = 0;
    }
}

void UiController::handoverFailed() {
    appRun = 0;
    launching[0] = 0;
    textf(message, sizeof(message), T_APP_NOT_SHOWN, appDisplayName(target));
}

void UiController::setNotice(const char *value) {
    ViewBuilder::formatText(notice, sizeof(notice), "%s", value ? value : "");
}

void UiController::abortApp(TextId why) {
    if (selfTestAbort(*this)) {
        return;
    }
    appRun = 0;
    handover = 0;
    launching[0] = 0;
    const size_t i = appIndex(target);
    mainMenu(i < appCount ? i : 0);
    if (why == T_STOPPING_APP) {
        message[0] = 0;
        textf(stopNote, sizeof(stopNote), why, appDisplayName(target));
    } else {
        textf(message, sizeof(message), why, appDisplayName(target));
    }
    if (target[0] && !stopping) {
        faultStop = 1;
        queued = R_STOP;
    }
}

void UiController::requestFailed() {
    fail(1, text(T_WORKER_UNAVAILABLE));
    clearSecrets();
}

} // namespace gui
} // namespace nbt
