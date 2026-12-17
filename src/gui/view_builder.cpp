// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/view_builder.hpp"
#include "nbt/gui/autostart_ui.hpp"
#include "nbt/gui/batch_ui.hpp"
#include "nbt/gui/files_ui.hpp"
#include "nbt/gui/install_view.hpp"
#include "nbt/gui/language_ui.hpp"
#include "nbt/gui/menu_keys.hpp"
#include "nbt/gui/phone_ui.hpp"
#include "nbt/gui/settings_sections.hpp"
#include "nbt/gui/shortcut_ui.hpp"
#include "nbt/gui/tools_ui.hpp"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

namespace nbt {
namespace gui {
namespace {

void addItem(UiView *v, const char *label) {
    if (v->itemCount < kItems) {
        ViewBuilder::formatText(v->items[v->itemCount++], sizeof(v->items[0]), "%s", label);
    }
}

void addAction(UiView *v, const char *label) {
    if (v->itemCount < kItems) {
        v->itemStyle[v->itemCount] = ItemAction;
    }
    addItem(v, label);
}

void addText(UiView *v, TextId id, const char *a = NULL, const char *b = NULL) {
    if (v->lineCount < kLines) {
        textf(v->lines[v->lineCount++], sizeof(v->lines[0]), id, a, b);
    }
}

void addLine(UiView *v, const char *line) {
    if (v->lineCount < kLines) {
        ViewBuilder::formatText(v->lines[v->lineCount++], sizeof(v->lines[0]), "%s", line);
    }
}

// A reason too long for one line goes on two, broken at a space when there is
// one in the second half (Chinese and Japanese have none: at a character).
void addWrapped(UiView *v, const char *reason) {
    size_t cut = utf8Fit(reason, kTextMax, kWrapColumns);
    if (reason[cut]) {
        size_t space = cut;
        while (space > cut / 2 && reason[space] != ' ') {
            --space;
        }
        cut = reason[space] == ' ' ? space : cut;
    }
    char first[kTextMax + 1];
    snprintf(first, sizeof(first), "%.*s", static_cast<int>(cut), reason);
    if (cut) {
        addLine(v, first);
    }
    if (reason[cut]) {
        addLine(v, reason + cut + (reason[cut] == ' ' ? 1 : 0));
    }
}

void buildSettings(const UiController &ui, UiView *v) {
    const bool manager = ui.managerSettings();
    if (manager) {
        sectionPageView(ui, *v); // settings_sections.hpp
        return;
    }
    textf(v->title, sizeof(v->title), T_APP_SETTINGS, ui.settingsApp);
    char label[kTextMax + 1];
    if (ui.settingsVersion[0]) {
        textf(label, sizeof(label), T_VERSION, ui.settingsVersion);
        addLine(v, label);
    }
    if (ui.message[0]) {
        addLine(v, ui.message);
    }
    if (autostartNote(ui, label, sizeof(label))) {
        addLine(v, label);
    }
    addText(v,
            ui.settings.count && ui.liveSettings ? T_APPLY_NOW
            : ui.settings.count                  ? T_APPLY_APP_NEXT
                                                 : T_NO_SETTINGS,
            ui.settingsApp);
    for (size_t i = 0; i < ui.settings.count; ++i) {
        const nbt_setting &s = ui.settings.items[i];
        textf(label, sizeof(label), T_SETTING_ROW, settingLabel(ui, s), settingChoice(ui, s.value));
        addItem(v, label);
    }
    autostartEntry(ui, label, sizeof(label)); // autostartItem()
    addItem(v, label);
    if (ui.stopEntry()) {
        textf(label, sizeof(label), T_STOP_APP, ui.settingsApp);
        addAction(v, label);
    }
    if (ui.unblockEntry()) {
        textf(label, sizeof(label), T_UNBLOCK_APP, ui.settingsApp);
        addAction(v, label);
    }
    if (ui.filesEntry()) { // its files, before Uninstall (filesItem)
        addAction(v, text(T_FILES));
    }
    textf(label, sizeof(label), T_UNINSTALL_APP, ui.settingsApp);
    addAction(v, label);
    if (!v->itemCount) {
        addAction(v, text(T_BACK));
    }
}

// What the driver acts on: application, versions, key, fault-code clearing.
// The approval stays bound to the package's SHA-256 (APPROVE), never shown.
void buildReview(const UiController &ui, UiView *v) {
    if (ui.inBatch()) {
        batchReviewView(ui, *v);
        return;
    }
    const bool update = ui.review.installed[0] != 0;
    textf(v->title, sizeof(v->title), update ? T_REVIEW_UPDATE : T_REVIEW_NEW);
    installIdentity(ui, *v);
    installSteps(ui, v);
    if (ui.review.developer[0]) {
        addText(v, T_DEVELOPER_KEY, ui.review.developer);
    }
    reviewPermissions(ui.review, update, v);
    if (ui.review.runTotal) { // a phone's "Update all": Install covers the rest of it
        char index[4], total[4];
        snprintf(index, sizeof(index), "%u", ui.review.runIndex);
        snprintf(total, sizeof(total), "%u", ui.review.runTotal);
        addText(v, ui.review.runIndex < ui.review.runTotal ? T_RUN_REVIEW : T_RUN_REVIEW_LAST,
                index, total);
    }
    addItem(v, text(T_CANCEL));
    addItem(v, text(T_INSTALL)); // any version, older ones too
}

void buildUninstall(const UiController &ui, UiView *v) {
    textf(v->title, sizeof(v->title), T_UNINSTALL_QUESTION, ui.settingsApp);
    if (ui.queued == R_REMOVE || ui.outstanding == R_REMOVE) {
        addLine(v, ui.message);
    }
    if (ui.phoneAction[0]) {
        addText(v, T_REQUESTED_BY, ui.phoneName);
    }
    addText(v, T_UNINSTALL_DELETES, ui.settingsApp);
    addText(v, T_CANNOT_UNDO);
    addItem(v, text(T_NO));
    addItem(v, text(T_YES_UNINSTALL));
}

void buildChoice(const UiController &ui, UiView *v) {
    if (ui.settingIndex >= ui.settings.count) {
        return;
    }
    const nbt_setting *s = &ui.settings.items[ui.settingIndex];
    ViewBuilder::formatText(v->title, sizeof(v->title), "%s", settingLabel(ui, *s));
    addText(v, ui.managerSettings() ? T_SETTINGS : T_APP_SETTINGS, ui.settingsApp);
    for (size_t i = 0; i < s->choice_count; ++i) {
        char label[kTextMax + 1];
        const char *choice = settingChoice(ui, s->choices[i]);
        if (strcmp(s->choices[i], s->value)) {
            ViewBuilder::formatText(label, sizeof(label), "%s", choice);
        } else {
            textf(label, sizeof(label), T_CURRENT_CHOICE, choice);
        }
        addItem(v, label);
    }
}

} // namespace

void ViewBuilder::formatText(char *out, size_t size, const char *format, ...) {
    va_list args;
    va_start(args, format);
    const int n = vsnprintf(out, size, format, args);
    va_end(args);
    if (n < 0) {
        out[0] = 0;
    } else if (static_cast<size_t>(n) >= size) {
        utf8TrimEnd(out); // cut at a whole character
    }
}

core::Status ViewBuilder::build(const UiController &ui, UiView &v) {
    memset(&v, 0, sizeof(v));
    v.screen = ui.screen;
    v.theme = currentTheme();
    v.phoneLink = ui.phoneLink;
    v.progress = v.modal.progress = v.stepProgress = -1;
    if (shortcutLaunchView(ui, v)) { // an App shortcut's application starting
        return core::Status();
    }
    // A background poll (every kPollMs on the waiting, pairing and review screens) does
    // not light the indicator; requests the driver started do.
    const bool poll =
        !ui.queued && (ui.outstanding == R_STATUS || ui.outstanding == R_RUNNING ||
                       ui.outstanding == R_SERVICES || ui.outstanding == R_PHONE_STATUS);
    v.busy =
        (ui.inputBusy() && !poll) || ui.stopping || ui.screen == Loading || ui.screen == Progress;
    switch (ui.screen) {
    case Loading:
        formatText(v.title, sizeof(v.title), "NBT App Manager %s", ui.version);
        addText(&v, T_LOADING_APPS);
        break;
    case Apps:
    case Restarting: // the list behind the restart's dialog (restart_ui.hpp)
        appMenuView(ui, v);
        break;
    case Settings:
        buildSettings(ui, &v);
        break;
    case Uninstall:
        buildUninstall(ui, &v);
        break;
    case Choice:
        buildChoice(ui, &v);
        break;
    case SpeedlockConfirm:
        textf(v.title, sizeof(v.title), T_SPEEDLOCK_QUESTION);
        addText(&v, T_SPEEDLOCK_WARN_SCOPE);
        addText(&v, T_SPEEDLOCK_WARN_LAW);
        addItem(&v, text(T_NO));
        addItem(&v, text(T_SPEEDLOCK_ENABLE));
        break;
    case LanguagePick:
        languageView(ui, v);
        break;
    case Files:
    case FileDelete:
    case UsbFiles:
        filesView(ui, v);
        break;
    case PairMethod:
    case Waiting:
    case PhoneConfirm:
    case Phones:
    case PhoneForget:
    case RestartIdrive:
    case Pairing:
        phoneView(ui, v);
        break;
    case Status:
    case GamepadTest:
        statusView(ui, v);
        break;
    case Tools:
    case SshConfirm:
        toolsView(ui, v);
        break;
    case SettingsSections:
        sectionsView(ui, v);
        break;
    case Shortcuts:
    case ShortcutPick:
        shortcutView(ui, v);
        break;
    case SelfTest:
    case SelfTestRun:
    case SelfTestAsk:
    case SelfTestResults:
        selfTestView(ui, v);
        break;
    case Review:
        buildReview(ui, &v);
        break;
    case Progress:
        installIdentity(ui, v);
        textf(v.title, sizeof(v.title), T_INSTALLING_TITLE);
        if (v.installCard) {
            textf(v.title, sizeof(v.title), T_UPDATE_INSTALLED);
        }
        if (ui.receiving ? ui.status.recvTotal != 0 : ui.inBatch()) { // "Update all"
            char count[12];
            snprintf(count, sizeof(count), "%u",
                     ui.receiving ? ui.status.recvTotal : ui.review.batchTotal);
            textf(v.title, sizeof(v.title), T_BATCH_TITLE, count);
        }
        if (!v.installCard) {
            addLine(&v, ui.message);
        }
        addWrapped(&v, ui.detail);
        installSteps(ui, &v);
        break;
    case Result:
    case Error:
        if (ui.screen == Result && !ui.resultKind && ui.status.state == W_INSTALLED &&
            ui.review.app[0] && strcmp(ui.review.app, "manager")) {
            installIdentity(ui, v);
            installSteps(ui, &v);
        }
        textf(v.title, sizeof(v.title),
              ui.screen == Error ? T_ERROR
              : ui.resultKind    ? T_TOOLS
                                 : T_INSTALL_OR_UPDATE);
        if (v.installCard) {
            textf(v.title, sizeof(v.title), T_UPDATE_INSTALLED);
        }
        if (!v.installCard) {
            addLine(&v, ui.message);
            addWrapped(&v, ui.detail);
        }
        addItem(&v, text(ui.screen == Result ? T_OK : (ui.fatal ? T_CLOSE : T_RETRY)));
        break;
    }
    const size_t focus =
        ui.screen == Settings && ui.managerSettings() ? sectionsVisibleFocus(ui) : ui.focus;
    v.focus = (v.itemCount && focus < v.itemCount) ? focus : 0;
    return core::Status();
}

void ViewBuilder::addWrapped(UiView *v, const char *text) {
    nbt::gui::addWrapped(v, text);
}

} // namespace gui
} // namespace nbt
