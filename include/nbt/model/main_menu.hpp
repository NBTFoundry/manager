// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_MODEL_MAIN_MENU_HPP
#define NBT_MODEL_MAIN_MENU_HPP

/* App Manager in iDrive's main menu (manager setting main_menu, Settings ›
 * App shortcuts; docs/head-unit-interfaces.md, "Where a plugin's entry
 * goes"). The release's NbtManager.xml puts the entry in the Media list
 * (state 20, after focus id 2270). With the setting applied, SETUP installs
 * pluginXmlMainMenu's rewrite instead: state 1 (ST_Start_Main_Selection)
 * after its last native entry (1058), event 51 returning there (model 40),
 * and App shortcut 1 anchored at 2270, where App Manager was. Read from
 * NBTevo_Y21432J's HmiMain3D, not yet seen in a car.
 *
 * The plugin keeps iDrive starting (plugin/main_menu_guard.cpp): with the
 * main-menu entry applied, each start of iDrive opens a window on flash that
 * closes once iDrive has run kMainMenuGuardMs. kMainMenuGuardStops starts in
 * a row that end inside it turn the setting off and put the Media list's
 * entry back. STL-free, no heap: the plugin links it. */

#include <stddef.h>
#include <stdint.h>

namespace nbt {
namespace model {

static const size_t kPluginXmlMax = 16384;

/* The main-menu XML for the release's `xml` in `out`: its size, or 0 when an
 * edit does not find its text exactly once or `size` is too small. */
size_t pluginXmlMainMenu(const char *xml, size_t length, char *out, size_t size);

static const uint64_t kMainMenuGuardMs = 60000;
static const unsigned kMainMenuGuardStops = 2;

/* state/manager/main-menu-guard: "<stops> <open>\n". */
struct MainMenuGuard {
    unsigned stops; // starts in a row that ended inside their window
    bool open;      // the last start has not lasted kMainMenuGuardMs yet
};

/* A start of iDrive with the main-menu entry applied: `record` as read
 * (absent: zero), then as to write. False: give up (the record is cleared). */
bool mainMenuGuardStart(MainMenuGuard &record);
/* The window's end: iDrive has run kMainMenuGuardMs. */
void mainMenuGuardSurvived(MainMenuGuard &record);
/* The file's text; false when malformed. */
bool mainMenuGuardParse(const char *text, size_t length, MainMenuGuard &record);
size_t mainMenuGuardFormat(const MainMenuGuard &record, char *out, size_t size);

} // namespace model
} // namespace nbt

#endif
