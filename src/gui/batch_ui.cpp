// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/batch_ui.hpp"

#include "nbt/gui/app_icons.hpp"
#include "nbt/gui/reply_parser.hpp"
#include "nbt/gui/restart_ui.hpp"
#include "nbt/gui/view_builder.hpp"
#include "nbt/gui/worker_text.hpp"
#include "nbt/install_progress.h"
#include "nbt/ui/page.hpp"

#include <stdio.h>
#include <string.h>

namespace nbt {
namespace gui {
namespace {

/* Its name as the menu shows it. */
const char *displayName(const char *app) {
    if (!strcmp(app, "manager")) {
        return "NBT Manager";
    }
    const char *name = appIconName(appIcon(app));
    return name && name[0] ? name : app;
}

void line(UiView &v, TextId id, const char *a = NULL, const char *b = NULL) {
    if (v.lineCount < kLines) {
        textf(v.lines[v.lineCount++], sizeof(v.lines[0]), id, a, b);
    }
}

void item(UiView &v, const char *label) {
    if (v.itemCount < kItems) {
        ViewBuilder::formatText(v.items[v.itemCount++], sizeof(v.items[0]), "%s", label);
    }
}

} // namespace

bool batchReviewStatus(const WorkerStatus &s) {
    return s.state == W_VERIFIED && s.batchTotal && !s.batchDone;
}

void enterBatchReview(UiController &ui, const WorkerStatus &s) {
    ui.receiving = false;
    ui.app[0] = 0;
    ui.review = s;
    ui.batch = BatchList();
    ui.go(Review); // Cancel alone until the list is read
    ui.queued = R_BATCH;
}

void batchReceiving(UiController &ui, const WorkerStatus &s) {
    if (s.recvDone != ui.recvSeen) { // the next package: its download from the start
        ui.recvSeen = s.recvDone;
        ui.stepPercent = 0;
    }
    unsigned index = s.state == W_RECEIVING ? s.recvDone + 1 : s.recvDone;
    index = index < 1 ? 1 : index > s.recvTotal ? s.recvTotal : index;
    char at[12], total[12];
    snprintf(at, sizeof(at), "%u", index);
    snprintf(total, sizeof(total), "%u", s.recvTotal);
    textf(ui.message, sizeof(ui.message), T_RECEIVING_PACKAGE);
    textf(ui.detail, sizeof(ui.detail), T_RUN_REVIEW_LAST, at, total);
}

bool batchSteps(const UiController &ui, UiView *v) {
    const WorkerStatus &s = ui.status;
    const bool arriving = ui.receiving && s.recvTotal;
    if (!arriving && !(ui.screen == Progress && !ui.receiving && ui.inBatch())) {
        return false;
    }
    unsigned percent = 0;
    if (arriving) { // those in, and the one arriving
        const unsigned part =
            s.state == W_RECEIVING ? (ui.stepPercent > 100u ? 100u : ui.stepPercent) : 0u;
        percent = (s.recvDone * 100u + part) / s.recvTotal;
    } else if (s.state == W_INSTALLING && s.runIndex && s.runTotal) {
        // Those installed, and the one under way: Unpack most of it, then its check.
        const unsigned step = ui.stepPercent > 100u ? 100u : ui.stepPercent;
        const unsigned part = ui.installStep == NBT_STEP_DECOMPRESS ? step * 6u / 10u
                              : ui.installStep == NBT_STEP_TEST     ? 60u + step * 4u / 10u
                              : ui.installStep == NBT_STEP_MOVE     ? 60u
                                                                    : 0u;
        percent = ((s.runIndex - 1u) * 100u + part) / s.runTotal;
    }
    percent = percent > 100u ? 100u : percent;
    const unsigned index = arriving ? 0u : 1u;
    v->installCount = 2;
    v->installIndex = index;
    v->installSteps[0] = NBT_STEP_DOWNLOAD;
    v->installSteps[1] = NBT_STEP_MOVE; // "Install"
    char position[16];
    snprintf(position, sizeof(position), "%u/2", index + 1);
    v->progress = static_cast<int>((index * 100u + percent) / 2u);
    v->stepProgress = static_cast<int>(percent);
    textf(v->stepLabel, sizeof(v->stepLabel), T_STEP_LABEL,
          text(arriving ? T_STEP_DOWNLOAD : T_STEP_MOVE), position);
    return true;
}

void batchProgress(UiController &ui, const WorkerStatus &s) {
    if (s.state == W_INSTALLING && s.app[0] && s.runTotal) {
        char index[4], total[4];
        snprintf(index, sizeof(index), "%u", s.runIndex);
        snprintf(total, sizeof(total), "%u", s.runTotal);
        if (strcmp(ui.app, s.app)) { // the next one: its bars from the start
            snprintf(ui.app, sizeof(ui.app), "%s", s.app);
            ui.installStep = strcmp(s.app, "manager") ? NBT_STEP_DECOMPRESS : NBT_STEP_MOVE;
            ui.stepPercent = 0;
        }
        textf(ui.message, sizeof(ui.message), T_INSTALLING_APP, displayName(s.app), s.proposed);
        textf(ui.detail, sizeof(ui.detail), T_RUN_REVIEW_LAST, index, total);
        return;
    }
    if (!s.batchDone) {
        if (s.state == W_VERIFIED && ReplyParser::samePackage(s, ui.review)) {
            return; // approved; the worker starts in a moment
        }
        char why[sizeof(ui.detail)];
        workerText(why, sizeof(why), s.message);
        ui.showResult(text(T_UPDATE_NOT_INSTALLED), why);
        ui.review = WorkerStatus();
        return;
    }
    char why[sizeof(ui.detail)];
    workerText(why, sizeof(why), s.message);
    ui.review = WorkerStatus();
    if (s.state == W_INSTALLED && !strcmp(s.app, "manager")) {
        restartForUpdate(ui, why); // NBT Manager, the last: it starts again
        return;
    }
    char installed[4], total[4], title[kTextMax + 1];
    snprintf(installed, sizeof(installed), "%u", s.batchInstalled);
    snprintf(total, sizeof(total), "%u", s.batchTotal);
    textf(title, sizeof(title), T_BATCH_DONE, installed, total);
    ui.showResult(title, s.state == W_FAILED ? why : "");
}

int batchReviewPress(UiController &ui, Key key) {
    if (key == KeyBack || ui.focus == 0 || !ui.batch.count) {
        ui.leaveSession(text(T_UPDATE_REJECTED));
        return 1;
    }
    if (ui.focus >= 2) {
        return 1; // a package's row: nothing to do
    }
    if (!ReplyParser::samePackage(ui.status, ui.review)) {
        if (!batchReviewStatus(ui.status)) {
            ui.leaveSession(text(T_SESSION_ENDED));
            return 1;
        }
        enterBatchReview(ui, ui.status); // changed: read and shown again
        return 1;
    }
    ui.go(Progress);
    ui.receiving = false;
    ui.app[0] = 0;
    ui.installStep = NBT_STEP_DECOMPRESS;
    ui.stepPercent = 0;
    ui.queued = R_APPROVE;
    textf(ui.message, sizeof(ui.message), T_INSTALLING_TITLE);
    ui.detail[0] = 0;
    return 1;
}

void batchReviewView(const UiController &ui, UiView &v) {
    char count[4], label[kTextMax + 1], versions[kTextMax + 1];
    snprintf(count, sizeof(count), "%u", ui.review.batchTotal);
    textf(v.title, sizeof(v.title), T_BATCH_TITLE, count);
    const BatchList &list = ui.batch;
    // What the driver must know before Install all: left out, keys, permissions.
    for (unsigned i = 0; i < list.count; ++i) {
        const BatchItem &e = list.items[i];
        if (!e.kept) {
            char reason[kTextMax + 1];
            workerText(reason, sizeof(reason), e.reason);
            line(v, T_BATCH_LEFT_OUT, e.app[0] ? displayName(e.app) : "-", reason);
        }
    }
    char devs[kTextMax + 1] = {};
    for (unsigned i = 0; i < list.count; ++i) {
        const BatchItem &e = list.items[i];
        if (e.kept && e.developer[0]) {
            const size_t used = strlen(devs);
            ViewBuilder::formatText(devs + used, sizeof(devs) - used, "%s%s: %s", used ? " · " : "",
                                    displayName(e.app), e.developer);
        }
    }
    if (devs[0] && v.lineCount < kLines) {
        ViewBuilder::formatText(v.lines[v.lineCount++], sizeof(v.lines[0]), "%s", devs);
    }
    for (unsigned i = 0; i < list.count; ++i) {
        const BatchItem &e = list.items[i];
        if (e.kept && e.newPermissions) {
            line(v, T_BATCH_ROW_NEW, displayName(e.app));
            WorkerStatus added = WorkerStatus();
            added.newPermissions = e.newPermissions;
            added.permissions = e.newPermissions;
            reviewPermissions(added, true, &v);
        }
    }
    // Actions at the top so Install all is always reachable without scrolling.
    item(v, text(T_CANCEL));
    if (list.count) {
        snprintf(count, sizeof(count), "%u", static_cast<unsigned>(ui.batchRows()));
        textf(label, sizeof(label), T_BATCH_INSTALL, count);
        if (v.itemCount < kItems) {
            v.itemStyle[v.itemCount] = ItemAction;
        }
        item(v, label);
    }
    for (unsigned i = 0; i < list.count && v.itemCount < kItems; ++i) {
        const BatchItem &e = list.items[i];
        if (!e.kept) {
            continue;
        }
        if (e.installed[0]) {
            ViewBuilder::formatText(versions, sizeof(versions), "%s \xE2\x80\x93 %s", e.installed,
                                    e.version);
        } else {
            snprintf(versions, sizeof(versions), "%s", e.version);
        }
        const size_t idx = v.itemCount;
        ViewBuilder::formatText(v.itemValue[idx], sizeof(v.itemValue[0]), "%s", versions);
        if (e.newPermissions) {
            v.itemFlags[idx] = ui::kItemWarn;
        }
        item(v, displayName(e.app));
    }
}

} // namespace gui
} // namespace nbt
