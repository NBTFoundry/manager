// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/settings_sections.hpp"

#include "nbt/gui/app_icons.hpp"
#include "nbt/gui/language_ui.hpp"
#include "nbt/gui/view_builder.hpp"
#include "nbt/ui/page.hpp"

#include <string.h>

namespace nbt {
namespace gui {
namespace {

int keySection(const char *key) {
    static const struct {
        const char *key;
        int section;
    } kKeys[] = {{"theme", SectionDisplay},       {"motion", SectionDisplay},
                 {"invert", SectionController},   {"release", SectionController},
                 {"native_audio", SectionSound},  {"phone_open", SectionPhone},
                 {"main_menu", SectionShortcuts}, {"debug_log", SectionMaintenance}};
    for (size_t i = 0; i < sizeof(kKeys) / sizeof(kKeys[0]); ++i) {
        if (!strcmp(key, kKeys[i].key)) {
            return kKeys[i].section;
        }
    }
    return SectionMaintenance;
}

const TextId kNames[kSettingsSections] = {T_SECTION_DISPLAY, T_SECTION_CONTROLLER,
                                          T_SECTION_SOUND,   T_SECTION_PHONE,
                                          T_SHORTCUTS,       T_SECTION_MAINTENANCE};

// " · " on Latin locales, or the locale's own separator on CJK.
void append(char *out, size_t size, const char *value) {
    if (!value || !value[0]) {
        return;
    }
    const char *raw = text(T_PERM_SEPARATOR);
    const bool latin = static_cast<unsigned char>(raw[0]) < 0x80;
    const size_t used = strlen(out);
    ViewBuilder::formatText(out + used, size - used, "%s%s", used ? (latin ? " · " : raw) : "",
                            value);
}

// What a section holds, at its row's right end.
void summary(const UiController &ui, int section, char *out, size_t size) {
    out[0] = 0;
    if (section == SectionDisplay) {
        for (size_t i = 0; i < ui.settings.count; ++i) {
            const nbt_setting &s = ui.settings.items[i];
            if (!strcmp(s.key, "theme")) {
                int theme = model::kThemeAuto;
                const bool followed = model::themeSettingParse(s.value, theme) &&
                                      theme == model::kThemeAuto &&
                                      model::themeName(currentTheme());
                append(out, size,
                       followed ? model::themeName(currentTheme()) : settingChoice(ui, s.value));
            }
        }
        append(out, size,
               model::languageName(model::languageEffective(ui.languageChoice, ui.carLanguage)));
        for (size_t i = 0; i < ui.settings.count; ++i) {
            const nbt_setting &s = ui.settings.items[i];
            if (!strcmp(s.key, "motion") && !strcmp(s.value, "off")) {
                char offText[kTextMax + 1];
                textf(offText, sizeof(offText), T_SETTING_ROW, settingLabel(ui, s),
                      settingChoice(ui, s.value));
                append(out, size, offText);
            }
        }
        return;
    }
    if (section == SectionController) {
        for (size_t i = 0; i < ui.settings.count; ++i) {
            const nbt_setting &s = ui.settings.items[i];
            if (keySection(s.key) == section && !strcmp(s.value, "on")) {
                append(out, size, settingLabel(ui, s));
            }
        }
        if (!out[0]) {
            append(out, size, text(T_DEFAULT_VALUE));
        }
        return;
    }
    if (section == SectionSound) {
        for (size_t i = 0; i < ui.settings.count; ++i) {
            const nbt_setting &s = ui.settings.items[i];
            if (keySection(s.key) == section) {
                append(out, size, settingChoice(ui, s.value));
            }
        }
        return;
    }
    if (section == SectionPhone) {
        if (ui.phoneLink == PhoneLinkWifi) {
            append(out, size, text(T_PAIR_WIFI));
        } else if (ui.phoneLink == PhoneLinkUsb) {
            append(out, size, text(T_PAIR_USB));
        }
        for (size_t i = 0; i < ui.settings.count; ++i) {
            const nbt_setting &s = ui.settings.items[i];
            if (keySection(s.key) == section && !strcmp(s.value, "on") && !out[0]) {
                append(out, size, settingLabel(ui, s));
            }
        }
        if (!out[0]) {
            append(out, size, text(T_DEFAULT_VALUE));
        }
        return;
    }
    if (section == SectionShortcuts) {
        for (size_t i = 0; i < kShortcutEntries; ++i) {
            if (ui.shortcutApps[i][0]) {
                append(out, size, appDisplayName(ui.shortcutApps[i]));
            }
        }
        for (size_t i = 0; i < ui.settings.count; ++i) {
            const nbt_setting &s = ui.settings.items[i];
            if (keySection(s.key) == section && !strcmp(s.value, "on")) {
                append(out, size, settingLabel(ui, s));
            }
        }
        if (!out[0]) {
            append(out, size, text(T_DEFAULT_VALUE));
        }
        return;
    }
    append(out, size, ui.version);
    for (size_t i = 0; i < ui.settings.count; ++i) {
        const nbt_setting &s = ui.settings.items[i];
        if (keySection(s.key) == section && !strcmp(s.value, "on")) {
            append(out, size, settingLabel(ui, s));
        }
    }
}

void openSection(UiController &ui, int section) {
    ui.message[0] = 0;
    if (section == SectionShortcuts) {
        ui.go(Shortcuts);
        ui.shortcutsChanged = 0;
        ui.mainMenuChanged = 0;
        ui.queued = R_SHORTCUTS;
        return;
    }
    ui.settingsSection = section;
    ui.go(Settings);
    ui.focus = settingsSectionFirst(ui, section);
}

} // namespace

TextId settingsSectionName(int section) {
    return kNames[section >= 0 && section < kSettingsSections ? section : SectionMaintenance];
}

int settingsRowSection(const UiController &ui, size_t index) {
    if (index < ui.settings.count) {
        return keySection(ui.settings.items[index].key);
    }
    switch (static_cast<int>(index - ui.settings.count)) {
    case EntryLanguage:
        return SectionDisplay;
    case EntryPair:
    case EntryPhones:
        return SectionPhone;
    default: // Status, Self test, Tools
        return SectionMaintenance;
    }
}

size_t settingsSectionFirst(const UiController &ui, int section) {
    const size_t rows = ui.managerEntry(kManagerEntries);
    for (size_t i = 0; i < rows; ++i) {
        if (settingsRowSection(ui, i) == section) {
            return i;
        }
    }
    return rows;
}

bool sectionsShows(const UiController &ui, size_t index) {
    return settingsRowSection(ui, index) == ui.settingsSection;
}

size_t sectionsVisibleFocus(const UiController &ui) {
    size_t shown = 0;
    for (size_t i = 0; i < ui.focus; ++i) {
        shown += sectionsShows(ui, i) ? 1u : 0u;
    }
    return shown;
}

bool sectionsPress(UiController &ui, Key key) {
    if (ui.screen == SettingsSections) {
        if (ui.resetOrderConfirm) {
            if (key == KeyUp && ui.resetOrderFocus > 0) {
                --ui.resetOrderFocus;
            } else if (key == KeyDown && ui.resetOrderFocus == 0) {
                ++ui.resetOrderFocus;
            } else if (key == KeyBack || (key == KeySelect && ui.resetOrderFocus == 0)) {
                ui.resetOrderConfirm = false;
                ui.resetOrderFocus = 0;
            } else if (key == KeySelect) {
                ui.resetOrderConfirm = false;
                ui.resetOrderFocus = 0;
                ui.showToast(
                    text(ui.appMenu.reset(ui) ? T_APP_ORDER_RESET : T_CANNOT_SAVE_SETTING));
            }
            return true;
        }
        if (key == KeyUp || key == KeyDown) {
            return false; // the list's own steps
        }
        if (key == KeyBack) {
            ui.leaveSettings();
        } else if (key == KeySelect && ui.focus < kSettingsSections) {
            openSection(ui, static_cast<int>(ui.focus));
        } else if (key == KeySelect && ui.appMenu.enabled() && ui.focus == kSettingsSections) {
            ui.resetOrderConfirm = true;
            ui.resetOrderFocus = 0;
        }
        return true;
    }
    if (ui.screen != Settings || !ui.managerSettings()) {
        return false;
    }
    if (key == KeyBack) {
        const int section = ui.settingsSection;
        ui.message[0] = 0;
        ui.go(SettingsSections);
        ui.focus = static_cast<size_t>(section);
        return true;
    }
    if (key != KeyUp && key != KeyDown) {
        return false;
    }
    const size_t rows = ui.managerEntry(kManagerEntries);
    size_t at = ui.focus;
    do {
        if (key == KeyUp ? at == 0 : at + 1 >= rows) {
            return true; // the section's first or last row
        }
        at = key == KeyUp ? at - 1 : at + 1;
    } while (!sectionsShows(ui, at));
    ui.holding = 0;
    ui.focus = at;
    return true;
}

void sectionsView(const UiController &ui, UiView &v) {
    textf(v.title, sizeof(v.title), T_SETTINGS);
    for (int i = 0; i < kSettingsSections; ++i) {
        if (v.itemCount < kItems) {
            v.itemStyle[v.itemCount] = ItemEntry;
            v.itemFlags[v.itemCount] = ui::kItemNav;
            summary(ui, i, v.itemValue[v.itemCount], sizeof(v.itemValue[0]));
            textf(v.items[v.itemCount++], sizeof(v.items[0]), kNames[i]);
        }
    }
    if (ui.appMenu.enabled()) {
        v.itemStyle[v.itemCount] = ItemAction;
        textf(v.items[v.itemCount++], sizeof(v.items[0]), T_RESET_APP_ORDER);
    }
    if (ui.message[0]) {
        ViewBuilder::formatText(v.lines[v.lineCount++], sizeof(v.lines[0]), "%s", ui.message);
    }
    if (ui.resetOrderConfirm) {
        v.modal.shown = 1;
        textf(v.modal.title, sizeof(v.modal.title), T_RESET_ORDER_QUESTION);
        textf(v.modal.text, sizeof(v.modal.text), T_RESET_ORDER_NOTE);
        textf(v.modal.items[0], sizeof(v.modal.items[0]), T_NO);
        textf(v.modal.items[1], sizeof(v.modal.items[1]), T_YES_RESET);
        v.modal.itemCount = 2;
        v.modal.focus = ui.resetOrderFocus < 2 ? ui.resetOrderFocus : 0;
    }
}

void sectionPageView(const UiController &ui, UiView &v) {
    static const TextId kEntryTexts[kManagerEntries] = {T_LANGUAGE, T_ADD_PHONE, T_PAIRED_PHONES,
                                                        T_STATUS,   T_SELF_TEST, T_TOOLS};
    textf(v.title, sizeof(v.title), settingsSectionName(ui.settingsSection));
    if (ui.message[0] && v.lineCount < kLines) {
        ViewBuilder::formatText(v.lines[v.lineCount++], sizeof(v.lines[0]), "%s", ui.message);
    }
    bool settings = false;
    for (size_t i = 0; i < ui.managerEntry(kManagerEntries) && v.itemCount < kItems; ++i) {
        if (!sectionsShows(ui, i)) {
            continue;
        }
        char *label = v.items[v.itemCount];
        const size_t size = sizeof(v.items[0]);
        v.itemStyle[v.itemCount] = ItemEntry;
        v.itemFlags[v.itemCount] = ui::kItemNav;
        if (i < ui.settings.count) {
            const nbt_setting &s = ui.settings.items[i];
            ViewBuilder::formatText(label, size, "%s", settingLabel(ui, s));
            ViewBuilder::formatText(v.itemValue[v.itemCount], sizeof(v.itemValue[0]), "%s",
                                    settingChoice(ui, s.value));
            if (!strcmp(s.value, "on")) {
                v.itemFlags[v.itemCount] |= ui::kItemOk;
            }
            settings = true;
        } else if (i == ui.managerEntry(EntryLanguage)) {
            textf(label, size, T_LANGUAGE);
            languageValue(ui, v.itemValue[v.itemCount], sizeof(v.itemValue[0]));
        } else {
            textf(label, size, kEntryTexts[i - ui.settings.count]);
        }
        ++v.itemCount;
    }
    if (settings && v.lineCount < kLines) {
        const bool immediate =
            ui.settingsSection == SectionDisplay || ui.settingsSection == SectionPhone;
        textf(v.lines[v.lineCount++], sizeof(v.lines[0]),
              immediate ? T_APPLY_NOW : T_APPLY_MANAGER_NEXT);
    }
}

} // namespace gui
} // namespace nbt
