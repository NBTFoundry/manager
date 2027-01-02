// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/app_icons.hpp"
#include "nbt/gui/autostart_ui.hpp"
#include "nbt/gui/batch_ui.hpp"
#include "nbt/gui/files_ui.hpp"
#include "nbt/gui/language_ui.hpp"
#include "nbt/gui/menu_keys.hpp"
#include "nbt/gui/phone_ui.hpp"
#include "nbt/gui/reply_parser.hpp"
#include "nbt/gui/screen_motion.hpp"
#include "nbt/gui/settings_sections.hpp"
#include "nbt/gui/setup_ui.hpp"
#include "nbt/gui/shortcut_ui.hpp"
#include "nbt/gui/status_update.hpp"
#include "nbt/gui/tools_ui.hpp"
#include "nbt/gui/ui_controller.hpp"
#include "nbt/install_progress.h"
#include "nbt/time_limits.h"

#include <stdio.h>
#include <string.h>

namespace nbt {
namespace gui {
namespace {

bool polling(const UiController &ui) {
    return ui.screen == PhoneConfirm || (ui.screen == Uninstall && ui.phoneAction[0]) ||
           ui.screen == Waiting || ui.screen == Pairing || ui.screen == Settings ||
           ui.screen == Choice || ui.screen == Review || ui.screen == Progress ||
           (ui.screen == Apps && ui.stopping) ||
           (ui.screen == Result && !ui.resultKind && !ui.restart.dueMs) || filesPolling(ui);
}

} // namespace

int UiController::press(Key key) {
    if (screen == Restarting || (screen == Apps && trialSinceMs) ||
        (launching[0] && key != KeyBack && (screen == Apps || screen == Loading))) {
        return 0; // a restart, an update being checked, an App shortcut's start: no menu
    }
    resultStay |= screen == Result && key != KeySelect && key != KeyBack; // read at leisure
    if (screen == Apps && menuNote(*this)) { // its dialog: the push or BACK closes it
        if (key != KeySelect && key != KeyBack) {
            return 0;
        }
        closeMenuNote(*this);
        holding = 0;
        return 1;
    }
    if (screen == Apps && appMenu.press(*this, key)) {
        return 1;
    }
    if (key == KeyOption && (screen != Apps || !appMenu.enabled() || focus >= appCount)) {
        return optionKey(*this);
    }
    if (key != KeyUp && key != KeyDown && key != KeySelect && key != KeyBack && key != KeyOption) {
        return -1;
    }
    if ((screen == SettingsSections || (screen == Settings && managerSettings())) &&
        (key == KeyUp || key == KeyDown || !(inputBusy() || stopping)) &&
        sectionsPress(*this, key)) {
        return 1;
    }
    const size_t items = itemCount();
    if (key == KeyUp || key == KeyDown) {
        holding = 0;
        // Review draws Install (1) left of Cancel (0); Result draws Open (1) left of OK (0).
        const bool flipped =
            (screen == Review && !inBatch()) || (screen == Result && resultCanLaunch());
        const bool previous = (key == KeyUp) != flipped;
        if (previous && focus > 0) {
            --focus;
            return 1;
        }
        if (!previous && focus + 1 < items) {
            ++focus;
            return 1;
        }
        return 0;
    }
    if (inputBusy() || stopping) {
        if (!stopping && pollBusy()) { // pressed again once the poll is answered
            deferred = true;
            deferredKey = key;
            deferredScreen = screen;
            deferredFocus = focus;
            deferredSerial = viewSerial;
            deferredMs = clockMs;
        }
        return 0;
    }
    deferred = false;
    if (phonePress(*this, key) || statusPress(*this, key) || toolsPress(*this, key) ||
        selfTestPress(*this, key) || languagePress(*this, key) || autostartPress(*this, key) ||
        shortcutPress(*this, key)) {
        return 1;
    }
    switch (screen) {
    case Apps:
        if (key == KeyBack) {
            exitRequested = 1;
            return 1;
        }
        message[0] = 0;
        if (focus < appCount) {
            if (holding) {
                return 0;
            }
            holding = 1;
            holdKey = key;
            holdIndex = appMenu.appAt(focus, appCount);
            holdMs = clockMs;
            holdFired = 0;
            return 1;
        }
        strcpy(settingsApp, "manager");
        queued = R_SETTINGS;
        return 1;
    case Settings:
        if (managerSettings() && key == KeySelect && focus == managerEntry(EntryPair)) {
            go(PairMethod);
            return 1;
        }
        if (managerSettings() && key == KeySelect && focus == managerEntry(EntryPhones)) {
            queued = R_PHONES;
            return 1;
        }
        if (key == KeySelect && focus == stopItem() && stopEntry()) {
            strcpy(target, settingsApp);
            faultStop = 0;
            queued = R_STOP;
            textf(message, sizeof(message), T_STOPPING_APP, appDisplayName(target));
            memcpy(stopNote, message, sizeof(stopNote));
            return 1;
        }
        if (key == KeySelect && unblockEntry() && focus == unblockItem()) {
            queued = R_UNBLOCK;
            return 1;
        }
        if (key == KeySelect && !managerSettings() && focus == uninstallItem()) {
            go(Uninstall); // focus 0 is "No"
            return 1;
        }
        if (key == KeyBack || focus >= settings.count) {
            leaveSettings();
            return 1;
        }
        message[0] = 0;
        settingIndex = focus;
        go(Choice);
        {
            const nbt_setting *s = &settings.items[settingIndex];
            for (size_t i = 0; i < s->choice_count; ++i) {
                focus = !strcmp(s->choices[i], s->value) ? i : focus;
            }
        }
        return 1;
    case Choice:
        if (key == KeyBack || settingIndex >= settings.count ||
            focus >= settings.items[settingIndex].choice_count) {
            go(Settings);
            focus = settingIndex;
            return 1;
        }
        strcpy(settingValue, settings.items[settingIndex].choices[focus]);
        queued = R_SET;
        return 1;
    case Pairing:
        leaveSession(text(T_PAIRING_CLOSED));
        return 1;
    case Uninstall:
        if (phoneAction[0]) {
            queued = key == KeyBack || focus == 0 ? R_PHONE_NO : R_PHONE_YES;
            return 1;
        }
        if (key == KeyBack || focus == 0) {
            go(Settings);
            focus = uninstallItem();
            return 1;
        }
        strcpy(target, settingsApp);
        queued = R_REMOVE;
        textf(message, sizeof(message), T_UNINSTALLING_APP, appDisplayName(target));
        return 1;
    case Review:
        if (inBatch()) {
            return batchReviewPress(*this, key);
        }
        if (key == KeyBack || focus == 0) {
            leaveSession(text(T_UPDATE_REJECTED));
            return 1;
        }
        // Install is the one confirmation, for any version (older ones too).
        if (!ReplyParser::samePackage(status, review)) {
            if (status.state != W_VERIFIED || strcmp(status.app, app)) {
                leaveSession(text(T_SESSION_ENDED));
                return 1;
            }
            review = status;
            go(Review);
            return 1;
        }
        go(Progress);
        receiving = false;
        installStep = strcmp(review.app, "manager") ? NBT_STEP_DECOMPRESS : NBT_STEP_MOVE;
        stepPercent = 0;
        queued = R_APPROVE;
        textf(message, sizeof(message), T_INSTALLING_APP, appDisplayName(review.app),
              review.proposed);
        detail[0] = 0;
        return 1;
    case Result:
        if (key == KeySelect && resultCanLaunch() && focus == 1) {
            char openApp[kIdMax + 1];
            memcpy(openApp, review.app, sizeof(openApp));
            mainMenu(appIndex(openApp));
            strcpy(target, openApp);
            strcpy(launching, openApp);
            launchMs = clockMs;
            launchSinceMs = clockMs + kLaunchShowMs;
            queued = R_LIST; // the list with it first, as after OK (crash-intake #36)
            startAfterList = true;
            message[0] = 0;
            return 1;
        }
        queued = R_LIST; // an installation may have added an application
        mainMenu(appCount);
        message[0] = 0;
        return 1;
    case Error:
        if (fatal || key == KeyBack) {
            exitRequested = 1;
            return 1;
        }
        go(Loading);
        queued = R_LIST;
        return 1;
    default:
        return 0;
    }
}

int UiController::release(Key key) {
    if (!holding || key != holdKey) {
        return 0;
    }
    advanceHold(*this, clockMs);
    if (!holding) {
        return 1;
    }
    holding = 0;
    if (holdFired || screen != Apps || holdIndex >= appCount || inputBusy()) {
        return 0;
    }
    if (key == KeyOption) {
        return optionKey(*this);
    }
    strcpy(target, apps[holdIndex]);
    queued = R_START;
    message[0] = 0; // its row says "starting", then the wait does (shortcut_launch.cpp)
    strcpy(launching, target);
    launchMs = clockMs;
    launchSinceMs = clockMs + kLaunchShowMs;
    return 1;
}

int UiController::nextRequest(uint64_t nowMs, Request &request) {
    char *command = request.command;
    const size_t size = sizeof(request.command);

    command[0] = 0;
    clockMs = nowMs;
    advanceHold(*this, nowMs);
    restartPoll(*this, nowMs);
    if (outstanding || fatal) {
        return 0;
    }
    replayDeferred(nowMs);
    if (resultCloseDue(*this, nowMs)) {
        (void)press(KeySelect);
    }
    if (screen == Pairing && !queued && !connected) {
        if (nowMs >= pairingDeadlineMs) {
            leaveSession(text(T_PAIRING_TIMEOUT));
        } else {
            pairingLeftS = static_cast<unsigned>((pairingDeadlineMs - nowMs + 999u) / 1000u);
        }
    }
    if (exitRequested && queued == R_START) {
        queued = 0; // closing: what it started now would run unseen
    }
    int kind = queued;
    if (!kind) {
        // An update's check that just ended is asked about at once, not at the next poll.
        if (exitRequested || (nowMs < nextPollMs && !(trialSinceMs && setupNow(*this, nowMs)))) {
            return 0;
        }
        if (renameQuestionDue(*this, nowMs)) {
            renameDue = 0;
            go(RestartIdrive);
            restartRename = 1;
            return 0;
        }
        if (screen == Apps && !holding && !stopping) {
            kind = setupNow(*this, nowMs) ? R_SETUP : R_RUNNING;
        } else if (selfTestPoll(*this, kind)) {
        } else if (polling(*this)) {
            kind = filesPolling(*this) ? R_FILES_USB : R_STATUS;
            resultPolled = screen == Result && !runPending(*this);
        } else {
            return 0;
        }
    }
    request.timeoutMs = NBT_REPLY_MS;
    if (!phoneRequest(*this, kind, request) && formatCommand(kind, command, size)) {
        return -1;
    }
    queued = R_NONE;
    outstanding = kind;
    if ((kind == R_STATUS || kind == R_RUNNING || kind == R_PHONE_STATUS || kind == R_FILES_USB) &&
        nowMs <= UINT64_MAX - kPollMs) {
        nextPollMs = nowMs + (screen == SelfTestRun ? kSelfTestPollMs
                              : screen == Progress  ? kProgressPollMs
                                                    : kPollMs);
    }
    return 1;
}

} // namespace gui
} // namespace nbt
