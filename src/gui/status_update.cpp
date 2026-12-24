// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/status_update.hpp"
#include "nbt/gui/app_icons.hpp"
#include "nbt/gui/batch_ui.hpp"
#include "nbt/gui/reply_parser.hpp"
#include "nbt/gui/view_builder.hpp"
#include "nbt/gui/worker_text.hpp"
#include "nbt/install_progress.h"
#include <string.h>
namespace nbt {
namespace gui {
namespace {
/* The result screen, with the worker's reason in the current language. */
void result(UiController &ui, TextId what, const char *reason) {
    char why[sizeof(ui.detail)];
    workerText(why, sizeof(why), reason);
    ui.showResult(text(what), why);
}

/* A package arriving from a paired phone: the install screen from its first
 * byte, its download the first step (PROTOCOL.md "Install progress"). */
void startReceiving(UiController &ui) {
    ui.receiving = true;
    ui.arriving = ui.status.state == W_RECEIVING && ui.status.app[0] ? ui.status : WorkerStatus();
    ui.app[0] = 0;
    ui.installStep = NBT_STEP_DOWNLOAD;
    ui.stepPercent = 0;
    textf(ui.message, sizeof(ui.message), T_RECEIVING_PACKAGE);
    ui.detail[0] = 0;
    ui.recvSeen = ui.status.recvDone;
    if (ui.status.recvTotal) { // an "Update all" batch: this screen until its review
        batchReceiving(ui, ui.status);
    }
    ui.go(Progress);
    ui.queued = R_PROGRESS;
}

/* The install screen while the package arrives and is checked, until its review. */
void receivingUpdate(UiController &ui, const WorkerStatus &s) {
    if (s.state == W_RECEIVING &&
        s.app[0]) { // kept while it is checked, and until the next one says
        ui.arriving = s;
    }
    if (s.state == W_RECEIVING || (s.recvTotal && (s.state == W_SESSION || s.state == W_OPENED))) {
        if (s.recvTotal) { // a batch's packages arriving, checked, the next one
            batchReceiving(ui, s);
        }
        return;
    }
    if (s.state == W_SESSION || s.state == W_OPENED) { // "Checking the package"
        ui.stepPercent = 100;
        workerText(ui.detail, sizeof(ui.detail), s.message);
        return;
    }
    ui.receiving = false;
    if (batchReviewStatus(s)) { // a batch's last package checked: its review
        enterBatchReview(ui, s);
        return;
    }
    if (s.batchDone) { // a batch with nothing to review
        result(ui, T_UPLOAD_REJECTED, s.message);
        return;
    }
    if (s.state == W_VERIFIED && s.app[0]) {
        strcpy(ui.app, s.app);
        ui.review = s;
        ui.go(Review);
        return;
    }
    if (s.state == W_INSTALLING && s.app[0] && s.runTotal) {
        // An update of a run the driver approved: no review, its install.
        strcpy(ui.app, s.app);
        ui.review = s;
        ui.installStep = NBT_STEP_DECOMPRESS;
        ui.stepPercent = 0;
        textf(ui.message, sizeof(ui.message), T_INSTALLING_APP, appDisplayName(s.app), s.proposed);
        ui.detail[0] = 0;
        return;
    }
    if (s.state == W_FAILED) {
        // No CANCEL: the worker is done with it, and the phone's next package
        // may be on its way already.
        result(ui, T_UPLOAD_REJECTED, s.message);
        return;
    }
    ui.showResult(text(T_UPLOAD_INTERRUPTED), ""); // the phone stopped sending it
}
/* Screens a phone's package takes over. */
bool givesWay(const UiController &ui) {
    return ui.screen == Apps || ui.screen == Waiting || ui.screen == Settings ||
           ui.screen == Choice || (ui.screen == Result && ui.resultPolled);
}
} // namespace
bool packageWaits(const UiController &ui, const WorkerStatus &s) {
    return (batchReviewStatus(s) && !ui.inBatch()) || s.state == W_RECEIVING ||
           (s.state == W_VERIFIED && s.app[0] && !ReplyParser::samePackage(s, ui.review));
}
bool runPending(const UiController &ui) {
    return ui.review.runTotal && ui.review.runIndex < ui.review.runTotal;
}
void updateUiStatus(UiController &ui) {
    const WorkerStatus &s = ui.status;
    if (givesWay(ui) && batchReviewStatus(s)) {
        enterBatchReview(ui, s);
        return;
    }
    if (givesWay(ui) && s.state == W_VERIFIED && s.app[0]) {
        strcpy(ui.app, s.app);
        ui.review = s;
        ui.go(Review);
        return;
    }
    // Over a result too: a run's next package, or one sent right after pairing.
    if ((givesWay(ui) || ui.screen == Pairing || (ui.screen == Result && runPending(ui))) &&
        s.state == W_RECEIVING) {
        startReceiving(ui);
        return;
    }
    const bool ours = ui.app[0] && !strcmp(s.app, ui.app);
    // "Stopping <app>" is still the message shown (Settings) or the stop came
    // from the menu (its row says it): the outcome replaces it.
    const bool stopShown = ui.stopNote[0] && (!strcmp(ui.message, ui.stopNote) ||
                                              (ui.screen == Apps && !ui.message[0]));
    switch (ui.screen) {
    case Apps:
    case Settings:
        if (!ui.stopping) {
            return;
        }
        if (s.state == W_FAILED) {
            if (ui.screen == Settings || stopShown) {
                textf(ui.message, sizeof(ui.message), T_CANNOT_STOP, appDisplayName(ui.target));
            }
        } else if (!strcmp(s.message, "Application stopped")) {
            if (ui.screen == Settings) {
                char toast[kTextMax + 1];
                textf(toast, sizeof(toast), T_APP_STOPPED, appDisplayName(ui.target));
                ui.message[0] = 0;
                ui.showToast(toast);
            } else if (stopShown) {
                ui.message[0] = 0; // on the menu, its row no longer says "running"
            }
        } else {
            return;
        }
        ui.stopNote[0] = 0;
        ui.stopping = 0;
        ui.queued = R_RUNNING;
        return;
    case Waiting:
    case Pairing:
        if (ui.screen == Pairing && ui.phoneUsb && s.state == W_IDLE) {
            return;
        }
        if (s.state == W_SESSION && !s.app[0]) {
            return;
        }
        if (s.state == W_OPENED && !s.app[0]) {
            ui.focus = ui.connected ? ui.focus : 0; // one item (Cancel) once connected
            ui.connected = 1;
            return;
        }
        if (s.state == W_VERIFIED && s.app[0]) {
            strcpy(ui.app, s.app);
            ui.review = s;
            ui.go(Review);
            return;
        }
        result(ui, s.state == W_FAILED ? T_UPLOAD_REJECTED : T_SESSION_ENDED, s.message);
        ui.queued = R_CANCEL;
        return;
    case Review:
        if (ReplyParser::samePackage(s, ui.review)) {
            return;
        }
        if (ui.inBatch() && batchReviewStatus(s)) { // its list changed
            enterBatchReview(ui, s);
            return;
        }
        if (s.state == W_VERIFIED && ours) {
            ui.review = s;
            ui.go(Review);
            return;
        }
        result(ui, T_SESSION_ENDED, s.message);
        ui.queued = R_CANCEL;
        return;
    case Progress:
        if (ui.receiving) {
            receivingUpdate(ui, s);
            return;
        }
        if (ui.inBatch()) {
            batchProgress(ui, s);
            return;
        }
        if (s.state == W_RECEIVING && runPending(ui)) {
            // The phone sends the run's next package once this one ended: the
            // worker then reports the download, not this outcome.
            startReceiving(ui);
            return;
        }
        if (s.state == W_INSTALLING && ours) {
            workerText(ui.detail, sizeof(ui.detail), s.message);
            return;
        }
        if (s.state == W_INSTALLED && ours) {
            if (strcmp(s.app, "manager")) {
                ui.showResult(text(ui.review.installed[0] ? T_UPDATE_INSTALLED : T_W_APP_INSTALLED),
                              s.installed);
            } else { // "NBT Manager <version> starts in a moment": the GUI ends then
                char why[sizeof(ui.detail)];
                workerText(why, sizeof(why), s.message);
                restartForUpdate(ui, why); // a dialog until then, no input (restart_ui.hpp)
            }
        } else {
            result(ui, s.state == W_FAILED ? T_UPDATE_FAILED : T_UPDATE_NOT_INSTALLED, s.message);
        }
        return;
    case Result:
        if (runPending(ui)) { // polled for the run's next package only
            return;
        }
        if (s.message[0]) {
            workerText(ui.detail, sizeof(ui.detail), s.message);
        }
        return;
    default:
        return;
    }
}

} // namespace gui
} // namespace nbt
