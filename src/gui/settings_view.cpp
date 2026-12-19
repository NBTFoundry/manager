// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/app_icons.hpp"
#include "nbt/gui/autostart_ui.hpp"
#include "nbt/gui/language_ui.hpp"
#include "nbt/gui/settings_sections.hpp"
#include "nbt/gui/view_builder.hpp"
#include "nbt/ui/page.hpp"

#include <string.h>

namespace nbt {
namespace gui {
namespace {

void addItem(UiView &v, const char *label, ItemStyle style = ItemEntry) {
    if (v.itemCount < kItems) {
        v.itemStyle[v.itemCount] = static_cast<unsigned char>(style);
        ViewBuilder::formatText(v.items[v.itemCount++], sizeof(v.items[0]), "%s", label);
    }
}

void addText(UiView &v, TextId id, const char *a = NULL, const char *b = NULL) {
    if (v.lineCount < kLines) {
        textf(v.lines[v.lineCount++], sizeof(v.lines[0]), id, a, b);
    }
}

void addLine(UiView &v, const char *line) {
    if (v.lineCount < kLines) {
        ViewBuilder::formatText(v.lines[v.lineCount++], sizeof(v.lines[0]), "%s", line);
    }
}

} // namespace

void settingsPageView(const UiController &ui, UiView &v) {
    if (ui.managerSettings()) {
        sectionPageView(ui, v);
        return;
    }
    const char *appName = appDisplayName(ui.settingsApp);
    textf(v.title, sizeof(v.title), T_APP_SETTINGS, appName);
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
            appName);
    for (size_t i = 0; i < ui.settings.count; ++i) {
        const nbt_setting &s = ui.settings.items[i];
        const size_t idx = v.itemCount;
        if (idx < kItems) {
            v.itemFlags[idx] = ui::kItemNav;
            ViewBuilder::formatText(v.itemValue[idx], sizeof(v.itemValue[0]), "%s",
                                    settingChoice(ui, s.value));
        }
        addItem(v, settingLabel(ui, s));
    }
    if (v.itemCount < kItems) {
        v.itemFlags[v.itemCount] = ui.autostart ? ui::kItemOk : 0;
        textf(v.itemValue[v.itemCount], sizeof(v.itemValue[0]),
              ui.autostart ? T_VALUE_ON : T_VALUE_OFF);
    }
    addItem(v, text(T_START_WITH_CAR));
    if (ui.stopEntry()) {
        textf(label, sizeof(label), T_STOP_APP, appName);
        addItem(v, label, ItemAction);
    }
    if (ui.unblockEntry()) {
        textf(label, sizeof(label), T_UNBLOCK_APP, appName);
        addItem(v, label, ItemAction);
    }
    if (ui.filesEntry()) {
        if (v.itemCount < kItems) {
            v.itemFlags[v.itemCount] = ui::kItemNav;
        }
        addItem(v, text(T_FILES));
    }
    textf(label, sizeof(label), T_UNINSTALL_APP, appName);
    addItem(v, label, ItemAction);
    if (!v.itemCount) {
        addItem(v, text(T_BACK), ItemAction);
    }
}

void uninstallPageView(const UiController &ui, UiView &v) {
    const char *appName = appDisplayName(ui.settingsApp);
    textf(v.title, sizeof(v.title), T_UNINSTALL_QUESTION, appName);
    if (ui.queued == R_REMOVE || ui.outstanding == R_REMOVE) {
        addLine(v, ui.message);
    }
    if (ui.phoneAction[0]) {
        addText(v, T_REQUESTED_BY, ui.phoneName);
    }
    addText(v, T_UNINSTALL_DELETES, appName);
    addText(v, T_CANNOT_UNDO);
    addItem(v, text(T_NO));
    addItem(v, text(T_YES_UNINSTALL), ItemAction);
    v.confirmCard = true;
}

void choicePageView(const UiController &ui, UiView &v) {
    if (ui.settingIndex >= ui.settings.count) {
        return;
    }
    const nbt_setting *s = &ui.settings.items[ui.settingIndex];
    ViewBuilder::formatText(v.title, sizeof(v.title), "%s", settingLabel(ui, *s));
    addText(v, ui.managerSettings() ? T_SETTINGS : T_APP_SETTINGS, appDisplayName(ui.settingsApp));
    for (size_t i = 0; i < s->choice_count; ++i) {
        const size_t idx = v.itemCount;
        if (!strcmp(s->choices[i], s->value) && idx < kItems) {
            textf(v.itemValue[idx], sizeof(v.itemValue[0]), T_CURRENT_TAG);
            v.itemFlags[idx] = ui::kItemOk;
        }
        addItem(v, settingChoice(ui, s->choices[i]));
    }
}

} // namespace gui
} // namespace nbt
