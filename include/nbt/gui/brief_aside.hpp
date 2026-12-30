// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_GUI_BRIEF_ASIDE_HPP
#define NBT_GUI_BRIEF_ASIDE_HPP
/* iDrive's own short displays. When one of the listed displays takes the
 * screen from an application on the manager's panel, the GUI and the worker
 * stay alive with the application paused and the panel back with iDrive; when
 * iDrive gives the blank state back by itself (or the parent state, which the
 * hold turns into the blank state), the application is resumed (the worker's
 * show) instead of the manager being started again. Anything else is the
 * aside as before.
 *
 * The keep travels as a marker beside the signal line (`<signal path>-keep`,
 * `<sequence> keep|resume`), written before the signal it names. A GUI that
 * does not read it gets a plain `aside` and closes as before. Plugin-safe: no
 * heap, no STL. */
#include "nbt/gui/hmi_hold.hpp"

#include <stddef.h>
#include <stdint.h>

namespace nbt {
namespace gui {

/* Measured, car session 20261223T231039Z: 1695 is iDrive's Driving Experience
 * Control display (NBTevo_U19384I). Screen numbers differ between iDrive
 * versions; others stay unlisted until measured. */
static const int kBriefContexts[] = {1695}; // NBTevo_U19384I
/* After the aside, iDrive gives the blank state back within this, or the keep
 * ends with the aside as before (measured hand-back 7.0 to 8.3 s). */
static const uint64_t kBriefAsideMs = 15000;
/* iDrive on a context not listed this long in a row ends the keep. */
static const uint64_t kBriefOtherMs = 1000;
/* The GUI's own bound, should the plugin's signal be lost. */
static const uint64_t kBriefGuiMs = 20000;
/* A key this long before the focus loss is the driver's (media_focus.hpp). */
static const uint64_t kBriefKeyMs = 300;

bool briefContext(int context);
/* What the plugin sees this poll: BriefShort, iDrive shows a listed display;
 * BriefOther, a context not listed or unreadable; BriefDriver, a key since
 * kBriefKeyMs before the loss at `lostMs` (0: none recorded); BriefCar, the car
 * needs the screen (reverse, a call), checked before any hand-back. BriefNone
 * (the default of HmiHold::poll) tells nothing. */
BriefHint briefHint(int context, bool contextSafe, bool carNeedsScreen, uint64_t keyMs,
                    uint64_t lostMs);

enum HoldKeep { KeepNone = 0, KeepAside = 1, KeepResume = 2 };

/* `<signalPath>-keep`; -1 when it does not fit. */
int holdKeepPath(const char *signalPath, char *out, size_t size);
int holdKeepWrite(const char *path, uint64_t sequence, HoldKeep keep);
/* KeepNone unless the marker parses and names `sequence`. */
HoldKeep holdKeepRead(const char *path, uint64_t sequence);
HoldKeep holdKeepParse(const char *text, size_t size, uint64_t sequence);

/* The GUI's step for one plugin signal (not SignalFront). `appShown`: an
 * application is on its panel; `kept`: it keeps one paused for a resume. */
enum AsideStep { StepShow, StepPause, StepClose, StepHide, StepKeep, StepResume, StepNothing };
AsideStep asideStep(HoldSignal signal, HoldKeep keep, bool installing, bool appShown, bool kept);

} // namespace gui
} // namespace nbt

#endif
