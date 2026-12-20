// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_LAUNCHER_DISPLAY_GATE_HPP
#define NBT_LAUNCHER_DISPLAY_GATE_HPP

#include <stdio.h>

namespace nbt {
namespace launcher {

/* The owner's switches for the original NBT's car screen, manager/display
 * (nbt/display/wal.hpp), for the installer:
 *   --display-status   prints its state
 *   --display-enable   on: removes the file (off and any failure)
 *   --display-disable  off, whatever happens (from the GUI's next start)
 *   --display-retry    the recorded failure removed; off stays
 * Each prints one line, "DISPLAY on", "DISPLAY off", "DISPLAY trying <version>" or
 * "DISPLAY failed <version>: <reason>", and returns 0; 1, with "DISPLAY error <errno>", when
 * the manager's folder cannot be read or written; 2 for another verb. */
bool isDisplayVerb(const char *verb);
int displayVerb(const char *verb, const char *root, FILE *out);

} // namespace launcher
} // namespace nbt

#endif
