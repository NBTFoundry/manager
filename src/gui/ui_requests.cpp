// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/app_icons.hpp"
#include "nbt/gui/status_update.hpp"
#include "nbt/gui/ui_controller.hpp"
#include "nbt/gui/worker_channel.hpp"

#include "nbt/core/system.hpp"
#include "nbt/gui/phone_ui.hpp"
#include "nbt/gui/reply_parser.hpp"
#include "nbt/gui/setup_ui.hpp"
#include "nbt/gui/view_builder.hpp"
#include "nbt/gui/worker_client.hpp"
#include "nbt/install_progress.h"
#include "nbt/log.h"

#include <string.h>

namespace nbt {
namespace gui {

int UiController::parseStatus(const char *replyText, WorkerStatus &statusOut) {
    return ReplyParser::parseStatus(replyText, statusOut);
}

int UiController::reply(const char *replyText, uint64_t nowMs) {
    WorkerStatus workerStatus;
    if (!replyText || !outstanding) {
        return -1;
    }
    const int kind = outstanding;
    outstanding = R_NONE;
    if (kind >= R_PHONE_STATUS) {
        const int taken = phoneReply(*this, kind, replyText, nowMs);
        return taken < 0 && !fatal ? protocolError(kind) : taken;
    }
    switch (kind) {
    case R_LIST:
        if (ReplyParser::isError(replyText)) {
            fail(0, text(T_CANNOT_LIST));
            return 0;
        }
        if (ReplyParser::parseApps(*this, replyText)) {
            break;
        }
        appIconsRefresh();
        appMenu.reconcile(*this);
        hiddenDue = appCount == kAppsMax;
        queued = R_RUNNING;
        if (startAfterList && !strcmp(launching, target)) { // Open on an install's result
            const size_t i = appIndex(target);
            queued = i < appCount ? R_START : R_RUNNING; // on the list now: started
            focus = i < appCount ? appMenu.positionOf(i, appCount) : focus;
            launching[0] = i < appCount ? launching[0] : 0;
        }
        startAfterList = false;
        return 0;
    case R_RUNNING:
        if (ReplyParser::isError(replyText)) {
            fail(0, text(T_CANNOT_LIST));
            return 0;
        }
        if (ReplyParser::parseRunning(*this, replyText)) {
            break;
        }
        if (appRun) { // the application on the panel: running, then gone (it ended)
            appRun = targetRunning ? 2 : appRun == 2 ? 3 : appRun;
        }
        selfTestRunning(*this);
        if (screen == Loading) {
            go(Apps);
        }
        if (focus >= itemCount()) {
            focus = itemCount() - 1;
        }
        if (listStale && !queued && nowMs >= listReloadMs) { // installed since the last LIST
            listReloadMs = nowMs <= UINT64_MAX - kStaleListMs ? nowMs + kStaleListMs : nowMs;
            queued = R_LIST;
        }
        if (screen == Apps && !queued && !holding) {
            // SETUP first, so a manager on trial shows its check at once, the
            // menu busy until the answer (setup_ui.hpp); else which applications
            // run only their service: nothing the menu shows while an
            // application has the panel, so not asked then (the worker lists
            // the applications folder for it, every second).
            queued = setupNow(*this, nowMs) ? R_SETUP : appRun ? R_PHONE_STATUS : R_SERVICES;
        }
        return 0;
    case R_SERVICES:
        if (ReplyParser::isError(replyText) || ReplyParser::parseServices(*this, replyText)) {
            memset(service, 0, sizeof(service));
        }
        if (screen == Apps && !queued && !holding) {
            // One notice at a time: the count is asked for once the last one is closed.
            queued = hiddenDue && !notice[0] ? R_HIDDEN : R_PHONE_STATUS;
        }
        return 0;
    case R_HIDDEN:
        hiddenReply(replyText);
        return 0;
    case R_SESSION:
        if (!sessionReply(*this, replyText, nowMs)) {
            return 0;
        }
        break;
    case R_STATUS:
        if (ReplyParser::parseStatus(replyText, workerStatus)) {
            break;
        }
        if (resultPolled && screen == Result && !packageWaits(*this, workerStatus)) {
            resultPolled = 0; // the result keeps what it says
            return 0;
        }
        status = workerStatus;
        updateUiStatus(*this);
        resultPolled = 0;
        if (!queued && screen == Progress) { // its bars
            queued = R_PROGRESS;
        }
        if (!queued && screen != Apps && screen != Loading && screen != Progress &&
            screen != Result && screen != Error) {
            queued = R_PHONE_STATUS;
        }
        return 0;
    case R_PROGRESS: {
        unsigned step = 0, percent = 0;
        if (ReplyParser::parseProgress(replyText, step, percent)) {
            break;
        }
        if (step != NBT_STEP_NONE && !(receiving && step != NBT_STEP_DOWNLOAD)) {
            installStep = step;
            stepPercent = percent;
        }
        return 0;
    }
    case R_BATCH: // on Cancel once listed
        if (!ReplyParser::parseBatch(*this, replyText)) {
            return 0;
        }
        break;
    case R_START:
        if (selfTestStarted(*this, replyText)) {
            return 0;
        }
        if (!strcmp(replyText, "OK")) {
            // Started without the screen (it runs in the background): the
            // manager stays open, its list showing the application running.
            // A start with the car never comes here (the worker's --autostart).
            message[0] = 0; // its row shows it running
            launching[0] = 0;
            strcpy(holdTarget, target);
            queued = R_RUNNING;
            return 0;
        }
        if (!strcmp(replyText, "OK screen")) {
            handover = 1; // the GUI hands the panel over, keeping iDrive held
            return 0;
        }
        if (!ReplyParser::isError(replyText)) {
            break;
        }
        launching[0] = 0; // the list, saying why
        if (!strcmp(replyText, "ERR quarantined")) {
            strcpy(quarantinedApp, target);
        }
        textf(message, sizeof(message),
              !strcmp(replyText, "ERR running")        ? T_ALREADY_RUNNING
              : !strcmp(replyText, "ERR screen")       ? T_SCREEN_TAKEN
              : !strcmp(replyText, "ERR quarantined")  ? T_BLOCKED_FAULTS
              : !strcmp(replyText, "ERR incompatible") ? T_APP_NEEDS_UPDATE
              : !strcmp(replyText, "ERR usb-busy")     ? T_USB_PHONE_RELEASE
                                                       : T_CANNOT_START,
              appDisplayName(target));
        queued = R_RUNNING;
        return 0;
    case R_STOP:
        if (!strcmp(replyText, "OK")) {
            stopping = 1;
            nextPollMs = nowMs;
            return 0;
        }
        if (!ReplyParser::isError(replyText)) {
            break;
        }
        textf(message, sizeof(message), T_CANNOT_STOP, appDisplayName(target));
        queued = R_RUNNING;
        return 0;
    case R_REMOVE:
        if (!strcmp(replyText, "OK") || !strcmp(replyText, "ERR missing")) {
            char toast[kTextMax + 1];
            textf(toast, sizeof(toast), T_APP_UNINSTALLED_NAMED, appDisplayName(target));
            queued = R_LIST; // reload the list without it
            mainMenu(0);
            message[0] = 0;
            showToast(toast);
            return 0;
        }
        if (!ReplyParser::isError(replyText)) {
            break;
        }
        go(Settings);
        focus = uninstallItem(); // as after No: on Uninstall
        textf(message, sizeof(message),
              !strcmp(replyText, "ERR running") ? T_STOP_FIRST
              : !strcmp(replyText, "ERR busy")  ? T_BUSY_UNINSTALL_LATER
                                                : T_CANNOT_UNINSTALL,
              appDisplayName(target));
        queued = R_RUNNING;
        return 0;
    case R_APPROVE:
        if (!strcmp(replyText, "OK installing")) {
            detail[0] = 0;
            nextPollMs = nowMs;
            return 0;
        }
        if (!ReplyParser::isError(replyText)) {
            break;
        }
        showResult(text(T_INSTALL_FAILED), "");
        queued = R_STATUS;
        return 0;
    case R_CANCEL:
        if (strcmp(replyText, "OK")) {
            break;
        }
        return 0;
    case R_SETTINGS:
        if (ReplyParser::isError(replyText)) {
            if (screen != Apps) {
                leaveSettings();
            }
            textf(message, sizeof(message),
                  managerSettings() ? T_CANNOT_READ_SETTINGS : T_CANNOT_READ_APP_SETTINGS,
                  appDisplayName(settingsApp));
            return 0;
        }
        if (ReplyParser::parseSettings(*this, replyText)) {
            break;
        }
        if (screen == Apps) { // the manager's opens on its sections (settings_sections.hpp)
            go(managerSettings() ? SettingsSections : Settings);
        }
        if (settingsUpdate && !message[0]) { // its page opens, to uninstall it
            textf(message, sizeof(message), T_APP_NEEDS_UPDATE, appDisplayName(settingsApp));
        }
        if (focus >= itemCount()) {
            focus = 0;
        }
        return 0;
    case R_SET:
        if (strcmp(replyText, "OK") && !ReplyParser::isError(replyText)) {
            break;
        }
        go(Settings);
        focus = settingIndex;
        if (strcmp(replyText, "OK")) {
            showToast(text(T_CANNOT_SAVE_SETTING));
        } else {
            noteSettingSaved();
        }
        queued = R_SETTINGS;
        return 0;
    case R_UNBLOCK:
        if (!strcmp(replyText, "OK")) {
            char toast[kTextMax + 1];
            quarantinedApp[0] = 0;
            go(Settings);
            textf(toast, sizeof(toast), T_APP_UNBLOCKED, appDisplayName(settingsApp));
            showToast(toast);
            return 0;
        }
        if (!ReplyParser::isError(replyText)) {
            break;
        }
        textf(message, sizeof(message), T_CANNOT_UNBLOCK, appDisplayName(settingsApp));
        return 0;
    default:
        break;
    }
    return protocolError(kind);
}

void UiController::pump(WorkerChannel &channel) {
    char replyText[kReplyMax];
    char command[kCommandMax];
    bool ok = false;
    if (channel.take(replyText, sizeof(replyText), &ok, command, sizeof(command))) {
        const core::Result<uint64_t> replyTime = core::monotonicMs();
        const int taken = ok && replyTime.get() ? reply(replyText, replyTime.value()) : -1;
        if (!taken) {
            unreadReplies = 0;
            return;
        }
        if (taken > 0) { // answered, so alive: said once, until a reply is read again
            if (!unreadReplies++) {
                nbt_logf("worker request %.*s: its reply not understood; the worker stays",
                         static_cast<int>(strcspn(command, " ")), command);
            }
            return;
        }
        nbt_logf("worker request %.*s failed%s", static_cast<int>(strcspn(command, " ")), command,
                 ok ? ": its reply not understood" : "");
        if (ok) {
            channel.refuse(command); // a garbled one to the driver's request: both end
        } else {
            channel.stop(); // no reply
        }
        requestFailed();
        return;
    }
    Request request;
    const core::Result<uint64_t> nowResult = core::monotonicMs();
    if (channel.busy() || !nowResult.get() || nextRequest(nowResult.value(), request) != 1) {
        return;
    }
    if (!channel.submit(request)) {
        nbt_logf("worker request %.*s not sent", static_cast<int>(strcspn(request.command, " ")),
                 request.command);
        requestFailed();
    }
}

} // namespace gui
} // namespace nbt
