// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/view_builder.hpp"
#include "nbt/gui/app_icons.hpp"
#include "nbt/gui/autostart_ui.hpp"
#include "nbt/gui/batch_ui.hpp"
#include "nbt/gui/files_ui.hpp"
#include "nbt/gui/install_view.hpp"
#include "nbt/gui/language_ui.hpp"
#include "nbt/gui/menu_keys.hpp"
#include "nbt/gui/phone_ui.hpp"
#include "nbt/gui/screen_motion.hpp"
#include "nbt/gui/settings_sections.hpp"
#include "nbt/gui/shortcut_ui.hpp"
#include "nbt/gui/tools_ui.hpp"
#include "nbt/model/theme.hpp"
#include "nbt/ui/page.hpp"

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
    v.iconsSerial = appIconsSerial();
    v.progress = v.modal.progress = v.stepProgress = v.countdown = -1;
    if (shortcutLaunchView(ui, v)) { // an App shortcut's application starting
        return core::Status();
    }
    // A background poll (every kPollMs on the waiting, pairing and review screens) does
    // not light the indicator; requests the driver started do.
    const bool poll = !ui.queued && (ui.outstanding == R_STATUS || ui.outstanding == R_RUNNING ||
                                     ui.outstanding == R_SERVICES || ui.outstanding == R_HIDDEN ||
                                     ui.outstanding == R_PHONE_STATUS);
    v.busy = (ui.inputBusy() && !poll) || ui.stopping || ui.screen == Progress;
    switch (ui.screen) {
    case Loading:
        formatText(v.title, sizeof(v.title), "NBT App Manager");
        addText(&v, T_LOADING_APPS);
        v.spinner = 1;
        v.busy = 0;
        break;
    case Apps:
    case Restarting: // the list behind the restart's dialog (restart_ui.hpp)
        appMenuView(ui, v);
        break;
    case Settings:
        settingsPageView(ui, v);
        break;
    case Uninstall:
        uninstallPageView(ui, v);
        break;
    case Choice:
        choicePageView(ui, v);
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
        if (ui.receiving ? ui.status.recvTotal != 0 : ui.inBatch()) { // "Update all"
            char count[12];
            snprintf(count, sizeof(count), "%u",
                     ui.receiving ? ui.status.recvTotal : ui.review.batchTotal);
            textf(v.title, sizeof(v.title), T_BATCH_TITLE, count);
        }
        if (!v.installCard) { // a package still arriving: the same panel, named by what goes on
            v.installCard = true;
            formatText(v.installName, sizeof(v.installName), "%s",
                       ui.message[0] ? ui.message : text(T_INSTALLING_TITLE));
        }
        addWrapped(&v, ui.detail);
        installSteps(ui, &v);
        break;
    case Result:
    case Error:
        if (ui.screen == Result && !ui.resultKind && ui.resultInstalled && ui.review.app[0] &&
            strcmp(ui.review.app, "manager")) {
            installIdentity(ui, v);
            installSteps(ui, &v);
        }
        textf(v.title, sizeof(v.title),
              ui.screen == Error           ? T_ERROR
              : ui.resultKind == R_SESSION ? T_ADD_PHONE // a pairing that could not open
              : ui.resultKind              ? T_TOOLS
                                           : T_INSTALL_OR_UPDATE);
        if (v.installCard) {
            textf(v.title, sizeof(v.title),
                  ui.review.installed[0] ? T_UPDATE_INSTALLED : T_W_APP_INSTALLED);
        }
        if (!v.installCard) {
            addLine(&v, ui.message);
            addWrapped(&v, ui.detail);
        }
        v.resultLaunch = ui.resultCanLaunch();
        addItem(&v, text(ui.screen == Result ? T_OK : (ui.fatal ? T_CLOSE : T_RETRY)));
        if (v.resultLaunch) {
            addItem(&v, text(T_OPEN_APP));
        }
        if (resultCloses(ui)) {
            textf(v.hint, sizeof(v.hint), T_RESULT_AUTO_CLOSE);
        }
        break;
    }
    const size_t focus =
        ui.screen == Settings && ui.managerSettings() ? sectionsVisibleFocus(ui) : ui.focus;
    v.focus = (v.itemCount && focus < v.itemCount) ? focus : 0;
    if (ui.screen == Choice && ui.managerSettings() && ui.settingIndex < ui.settings.count &&
        !strcmp(ui.settings.items[ui.settingIndex].key, "theme") &&
        v.focus < ui.settings.items[ui.settingIndex].choice_count) {
        int themeChoice = model::kThemeAuto;
        if (model::themeSettingParse(ui.settings.items[ui.settingIndex].choices[v.focus],
                                     themeChoice)) {
            v.theme = model::themeEffective(themeChoice, currentCarTheme());
        }
    }
    if (ui.toastText[0] && ui.clockMs < ui.toastUntilMs) {
        formatText(v.toast, sizeof(v.toast), "%s", ui.toastText);
    }
    screenMotion(ui, v);
    return core::Status();
}

void ViewBuilder::addWrapped(UiView *v, const char *text) {
    nbt::gui::addWrapped(v, text);
}

} // namespace gui
} // namespace nbt
