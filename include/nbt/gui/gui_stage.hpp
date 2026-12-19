// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_GUI_GUI_STAGE_HPP
#define NBT_GUI_GUI_STAGE_HPP

#include <stddef.h>
#include <sys/types.h>

namespace nbt {
namespace gui {

/* Writes the GUI's current phase (`1..32` chars in `[A-Za-z0-9_.()-]`, one
 * space between two words) with its PID to RAM (or `<root>/gui-stage` under
 * NBT_TESTING) so the launcher can record the last stage in a crash report
 * when logs are off or scrubbed. */
void guiStageWrite(const char *root, pid_t pid, const char *stage);
bool guiStageRead(const char *root, pid_t pid, char *out, size_t size);

} // namespace gui
} // namespace nbt

#endif
