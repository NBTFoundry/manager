// SPDX-License-Identifier: MPL-2.0
/* iDrive's App shortcut entries 1-3 (raActions 102, 202, 302, NbtManager.xml): a press
 * starts `nbt-manager-launcher --shortcut<n>`, whose worker brings the
 * assigned application back or asks, in the shortcut record, for the manager
 * window (nbt/gui/shortcut_record.hpp). The plugin then opens it as for its
 * own entry. STL-free, no heap. */
#ifndef NBT_PLUGIN_SHORTCUT_HPP
#define NBT_PLUGIN_SHORTCUT_HPP

#include "framework.hpp"

#include <stdint.h>

namespace nbt {
namespace plugin {

/* A handler of `type` for `id` (a state's focus handler). */
void addHandler(bmw::PluginApp *app, unsigned id, unsigned type,
                bool (*stub)(void *, const bmw::Parcel &));
/* The three action handlers, and a log line for each focus or visible event
 * of the entries' states (110, 210, 310): how far a press gets in the car. */
void addShortcutHandlers(bmw::PluginApp *app);
/* Shows the App shortcut entries that have an application assigned
 * (manager/shortcuts) and hides the others; called at start and on each poll,
 * it acts only when the assignments changed, within the guard's window
 * (entry_guard.hpp). */
void pollShortcutEntries(bmw::PluginApp *app, uint64_t now);
/* While a press waits for its answer: poll every 250 ms, not every second. */
bool shortcutPending();
/* True once when the manager window is to open for the last press. */
bool shortcutOpenDue(uint64_t now);

} // namespace plugin
} // namespace nbt

#endif
