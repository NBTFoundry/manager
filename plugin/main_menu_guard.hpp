// SPDX-License-Identifier: MPL-2.0
/* App Manager in iDrive's main menu, kept only while iDrive starts with it
 * (nbt/model/main_menu.hpp, plugin/main_menu_guard.cpp). With the main-menu
 * entry applied (manager/main-menu-applied), each start of the plugin opens a
 * window on flash (state/manager/main-menu-guard) that closes once iDrive has
 * run a minute. Two starts in a row that end inside it turn the setting off
 * and start `nbt-manager-launcher --entry-reset`, which puts the release's
 * NbtManager.xml (the Media list's entry) back for the next start. A restart
 * the manager asks for removes the window first. STL-free, no heap. */
#ifndef NBT_PLUGIN_MAIN_MENU_GUARD_HPP
#define NBT_PLUGIN_MAIN_MENU_GUARD_HPP

#include <stdint.h>

namespace nbt {
namespace plugin {

/* At the plugin's start, before iDrive builds its menus from the XML's. */
void mainMenuGuardStart(uint64_t now);
/* Closes the window once it has lasted kMainMenuGuardMs (from pollShortcutEntries). */
void mainMenuGuardPoll(uint64_t now);

} // namespace plugin
} // namespace nbt

#endif
