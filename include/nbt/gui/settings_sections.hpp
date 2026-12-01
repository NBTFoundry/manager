// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_GUI_SETTINGS_SECTIONS_HPP
#define NBT_GUI_SETTINGS_SECTIONS_HPP

/* The manager's Settings in sections (src/gui/settings_sections.cpp): the first
 * page lists Display, Controller, Sound, Phone, App shortcuts and Maintenance;
 * each but App shortcuts (shortcut_ui.hpp) shows its own rows of the Settings
 * page. Rows keep their index in the whole page (settings.count + the
 * ManagerEntry for the entries), so every page and question behind a row works
 * as before; the view shows the section's rows and Up/Down steps between them. */

#include "nbt/gui/ui_controller.hpp"

#include <stddef.h>

namespace nbt {
namespace gui {

enum SettingsSection {
    SectionDisplay,     // Theme, Language
    SectionController,  // Invert knob, Hand back controller
    SectionSound,       // Native audio
    SectionPhone,       // Open from phone, Pair a phone, Paired phones
    SectionShortcuts,   // App shortcuts (shortcut_ui.hpp)
    SectionMaintenance, // Debug log, Status, Self test, Tools; any other setting
    kSettingsSections
};

/* A section's name (the sections page, the section's title). */
TextId settingsSectionName(int section);
/* The section of Settings row `index`. */
int settingsRowSection(const UiController &ui, size_t index);
/* The first row of `section`, or the page's item count when it has none. */
size_t settingsSectionFirst(const UiController &ui, int section);
/* The sections page, and BACK, Up and Down on a section's rows. */
bool sectionsPress(UiController &ui, Key key);
void sectionsView(const UiController &ui, UiView &view);
/* A section's page: the section's rows of the manager's Settings. */
void sectionPageView(const UiController &ui, UiView &view);
/* On a section's page: the focused row's place among the rows shown. */
size_t sectionsVisibleFocus(const UiController &ui);
/* Whether row `index` shows on the current section's page. */
bool sectionsShows(const UiController &ui, size_t index);

} // namespace gui
} // namespace nbt

#endif
