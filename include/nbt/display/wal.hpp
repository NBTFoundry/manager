// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_DISPLAY_WAL_HPP
#define NBT_DISPLAY_WAL_HPP

/* The original NBT's screen (docs/original-nbt.md, "Car screen"): NVIDIA's WalServer composes
 * it from windows numbered by WAL ids. The manager's windows are KD windows of its own (the
 * SDK's nbt/app/video_kd.hpp) on the WAL ids of its surface numbers (1290 -> 0x1290); WalControl
 * shows and hides them and sets their z, always behind the camera's and the videos' windows.
 * Behind nbt/display/layer_manager.hpp's calls, which use it on a unit without QNX Screen.
 * Only in the builds that can run there (nbt/platform/build.hpp). */
#include "nbt/platform/build.hpp"
#define NBT_WAL_DISPLAY NBT_WAL_CODE

#if NBT_WAL_DISPLAY

#include "nbt/fs.h"

#include <stddef.h>
#include <stdint.h>

namespace nbt {
namespace display {

/* True on a unit whose screen WalServer composes (platform::Unit::screen kWal). */
bool walScreen();

/* A KD window of this process realized on `surface`'s WAL id, then closed: what
 * surfaceBound() answers for the manager's own surfaces. */
void walOpened(int surface);
void walClosed(int surface);

/* The file that decides whether the GUI uses the car screen at all, manager/display:
 *   (none)                     used
 *   off                        never (launcher --display-disable; --display-enable removes it)
 *   trying <version>           the GUI is opening its window; left behind, that start ended
 *                              in the display's libraries or was ended from outside: the next one
 *                              tries once more, the one after it stays headless
 *   failed <version> <reason>  that version stays headless; another version tries again
 *                              (launcher --display-retry removes it, off stays). */
enum GateState { kGateOn = 0, kGateOff, kGateTrying, kGateFailed };
struct Gate {
    GateState state;
    char version[32];
    char reason[160];
};
/* kGateOn without the file or with one that says nothing known. */
Gate readGate(nbt_fs *fs);
int writeGate(nbt_fs *fs, GateState state, const char *version, const char *reason);
int clearGate(nbt_fs *fs);

/* The GUI's start: where the file is and its own version. Until then the car screen is used
 * with no record (tests of ScreenWindow alone). */
void gateStart(const char *root, const char *version);
/* Whether this start may open the car screen; false, with the reason, when it may not. A
 * second leftover `trying` of this version in a row becomes `failed` here. */
bool gateAllows(char *why, size_t size);
/* Around the first window's opening: `trying`, then the file removed once a frame was shown, or
 * `failed` with the reason (also from the display deadline's thread, before the process ends). */
void gateTrying();
void gateShown();
void gateFailed(const char *reason);

/* The launcher's, each 100 ms or so: the GUI alone makes way for a camera, and one that is silent
 * (no heartbeat for `silentMs`) does not. A video shown since its last beat: our windows are hidden
 * here (true). The GUI, if it comes back, reads the same notice and shows itself again. */
bool guardCamera(uint64_t silentMs);
/* Before a GUI is ended for its silence: its window must not outlive it on the screen. */
void hideWindows();

} // namespace display
} // namespace nbt

#endif // NBT_WAL_DISPLAY

#endif
