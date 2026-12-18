// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/settings_sections.hpp"

#include "nbt/gui/language_ui.hpp"
#include "nbt/gui/view_builder.hpp"

#include <string.h>

namespace nbt {
namespace gui {
namespace {

int keySection(const char *key) {
    static const struct {
        const char *key;
        int section;
    } kKeys[] = {{"theme", SectionDisplay},        {"motion", SectionDisplay},
                 {"invert", SectionController},    {"release", SectionController},
                 {"native_audio", SectionSound},   {"phone_open", SectionPhone},
                 {"debug_log", SectionMaintenance}};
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

// One more of a section's values: ", " before it (the catalogue trims the
// space), or the Chinese and Japanese one.
void append(char *out, size_t size, const char *value) {
    const char *separator = text(T_PERM_SEPARATOR);
    const bool spaced = static_cast<unsigned char>(separator[0]) < 0x80;
    const size_t used = strlen(out);
    ViewBuilder::formatText(out + used, size - used, "%s%s%s", used ? separator : "",
                            used && spaced ? " " : "", value);
}

// What a section holds, at its row's right end: what is chosen, what is on.
void summary(const UiController &ui, int section, char *out, size_t size) {
    for (size_t i = 0; i < ui.settings.count; ++i) {
        const nbt_setting &s = ui.settings.items[i];
        if (keySection(s.key) != section || !strcmp(s.value, "off")) {
            continue;
        }
        int theme = model::kThemeAuto; // Automatic: the one it gives
        const bool followed = !strcmp(s.key, "theme") && model::themeSettingParse(s.value, theme) &&
                              theme == model::kThemeAuto && model::themeName(currentTheme());
        append(out, size,
               followed                ? model::themeName(currentTheme())
               : strcmp(s.value, "on") ? settingChoice(ui, s.value)
                                       : settingLabel(ui, s));
    }
    if (section == SectionDisplay) {
        append(out, size,
               model::languageName(model::languageEffective(ui.languageChoice, ui.carLanguage)));
    }
}

void openSection(UiController &ui, int section) {
    ui.message[0] = 0;
    if (section == SectionShortcuts) {
        ui.go(Shortcuts);
        ui.shortcutsChanged = 0;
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
        if (key == KeyUp || key == KeyDown) {
            return false; // the list's own steps
        }
        if (key == KeyBack) {
            ui.leaveSettings();
        } else if (key == KeySelect && ui.focus < kSettingsSections) {
            openSection(ui, static_cast<int>(ui.focus));
        } else if (key == KeySelect && ui.appMenu.enabled() && ui.focus == kSettingsSections) {
            textf(ui.message, sizeof(ui.message),
                  ui.appMenu.reset(ui) ? T_APP_ORDER_RESET : T_CANNOT_SAVE_SETTING);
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
            v.itemStyle[v.itemCount] = ItemAction;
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
        if (i < ui.settings.count) {
            const nbt_setting &s = ui.settings.items[i];
            char row[kTextMax + 1];
            textf(row, sizeof(row), T_SETTING_ROW, settingLabel(ui, s), settingChoice(ui, s.value));
            ViewBuilder::formatText(label, size, "%s", row);
            settings = true;
        } else if (i == ui.managerEntry(EntryLanguage)) {
            char row[kTextMax + 1];
            languageEntry(ui, row, sizeof(row)); // as a setting
            ViewBuilder::formatText(label, size, "%s", row);
        } else {
            v.itemStyle[v.itemCount] = ItemAction;
            textf(label, size, kEntryTexts[i - ui.settings.count]);
        }
        ++v.itemCount;
    }
    if (settings && v.lineCount < kLines) {
        textf(v.lines[v.lineCount++], sizeof(v.lines[0]), T_APPLY_MANAGER_NEXT);
    }
}

} // namespace gui
} // namespace nbt
