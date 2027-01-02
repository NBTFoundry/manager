// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_GUI_GUI_STAGE_HPP
#define NBT_GUI_GUI_STAGE_HPP

#include <stddef.h>
#include <sys/types.h>

namespace nbt {
namespace gui {

/* Writes the GUI's current phase (words of `1..32` chars in `[A-Za-z0-9_.()-]`, one
 * space between two, kGuiStageMax in all) with its PID to RAM (or `<root>/gui-stage` under
 * NBT_TESTING) so the launcher can record the last stage in a crash report
 * when logs are off or scrubbed. */
static const size_t kGuiStageMax = 72;
void guiStageWrite(const char *root, pid_t pid, const char *stage);
bool guiStageRead(const char *root, pid_t pid, char *out, size_t size);

/* A failure's text as one word of a stage ("GLES vertex glShaderBinary (GL error 0x500)":
 * "GLES-vertex-glShaderBinary-0x500"): cut in the middle when too long, as its code is last. */
static const size_t kGuiStageWord = 32;
void guiStageWord(const char *text, char out[kGuiStageWord + 1]);

/* What the GUI does now, a static name, in memory only: cheap enough for each
 * step of the loop. guiStopped() is for the SIGTERM handler: it keeps the step
 * of the first stop, which the launcher sends the moment it counts the
 * heartbeat as lost. guiStoppedIn() is that step, NULL without a stop. */
void guiStep(const char *step);
void guiStopped();
const char *guiStoppedIn();

} // namespace gui
} // namespace nbt

#endif
