// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_DISPLAY_WAL_HPP
#define NBT_DISPLAY_WAL_HPP

/* The original NBT's screen (docs/original-nbt.md, "Car screen"): NVIDIA's WalServer composes
 * it from windows numbered by WAL ids. The manager's windows are KD windows of its own (the
 * SDK's nbt/app/video_kd.hpp) on the WAL ids of its surface numbers (1290 -> 0x1290); WalControl
 * shows and hides them and sets their z, always behind the camera's and the videos' windows.
 * Behind nbt/display/layer_manager.hpp's calls, which use it on a unit without QNX Screen.
 * Only in the builds that can run there (x86, and the host's for tests): NBT Evo's have none. */
#if !defined(__QNX__) || defined(__X86__)
#define NBT_WAL_DISPLAY 1
#else
#define NBT_WAL_DISPLAY 0
#endif

#if NBT_WAL_DISPLAY

#include "nbt/fs.h"

#include <stddef.h>

namespace nbt {
namespace display {

/* True on a unit whose screen WalServer composes (platform::Unit::qnxScreen false). */
bool walScreen();

/* A KD window of this process realized on `surface`'s WAL id, then closed: what
 * surfaceBound() answers for the manager's own surfaces. */
void walOpened(int surface);
void walClosed(int surface);

/* The file that decides whether the GUI uses the car screen at all, manager/display:
 *   (none)                     used
 *   off                        never (launcher --display-disable; --display-enable removes it)
 *   trying <version>           the GUI is opening its window; left behind, that start ended
 *                              in the display's libraries: failed at the next start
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
 * leftover `trying` of this version becomes `failed` here. */
bool gateAllows(char *why, size_t size);
/* Around the first window's opening: `trying`, then the file removed once a frame was shown, or
 * `failed` with the reason (also from the display deadline's thread, before the process ends). */
void gateTrying();
void gateShown();
void gateFailed(const char *reason);

} // namespace display
} // namespace nbt

#endif // NBT_WAL_DISPLAY

#endif
