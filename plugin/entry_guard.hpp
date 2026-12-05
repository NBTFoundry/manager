// SPDX-License-Identifier: MPL-2.0
/* The App shortcut entries' visibility guard (plugin/entry_guard.cpp): before
 * the plugin shows or hides an entry, it opens a 15 s window on flash
 * (state/manager/entries-guard). When iDrive stops twice in a row with a window
 * open, for this entry-visibility revision, hiding is off for good: the entries
 * stay shown, as in NbtManager.xml, and iDrive is never asked again. A new
 * visibility revision gets a new chance. STL-free, no heap. */
#ifndef NBT_PLUGIN_ENTRY_GUARD_HPP
#define NBT_PLUGIN_ENTRY_GUARD_HPP

#include <stdint.h>

namespace nbt {
namespace plugin {

/* False once hiding is off (read once, at the first call). */
bool entryGuardAllows();
/* Opens the window before setProperty calls. */
void entryGuardOpen(uint64_t now);
/* Closes the window once it has lasted kEntryGuardMs: iDrive survived. */
void entryGuardPoll(uint64_t now);

static const uint64_t kEntryGuardMs = 15000; // a failed setProperty ends iDrive at once

} // namespace plugin
} // namespace nbt

#endif
