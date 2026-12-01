// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_GUI_RESTART_UI_HPP
#define NBT_GUI_RESTART_UI_HPP

/* A restart under way (src/gui/restart_ui.cpp): NBT Manager about to end for
 * its approved update, or the head unit going down (IDRIVE RESTART). A dialog
 * over the list, with no answer: every key, tap, swipe and gamepad button is
 * ignored, and nothing starts from a phone. Holding BACK five seconds still
 * closes the manager (GuiSession::servicePanel); an update then starts at the
 * next opening. When nothing has happened by its time limit, the result
 * screen shows instead, as before the dialog. */

#include "nbt/gui/text_id.hpp"
#include "nbt/gui/ui_view.hpp"

#include <stdint.h>

namespace nbt {
namespace gui {

class UiController;

// An approved manager update shows for this long, then the GUI ends and the
// launcher starts the new release (NBT_MANAGER_GUI_EXIT_UPDATE).
static const unsigned kManagerRestartMs = 3000;
// How long the dialog waits for the GUI to end (an update) or the head unit
// to go down (it does within a second: car, 0.15.0).
static const unsigned kRestartGiveUpMs = 60000;

struct RestartState {
    uint64_t sinceMs;  // the dialog shows since; 0: none
    uint64_t dueMs;    // the GUI ends for the manager update then; 0: none
    uint64_t giveUpMs; // then the result screen instead
    int title;         // a TextId
    int resultKind;    // the result's kind (R_IDRIVE_RESTART from Tools), else 0
};

/* The manager update approved and installed: `detail` is the worker's
 * "NBT Manager <version> starts in a moment", in the car's language. */
void restartForUpdate(UiController &ui, const char *detail);
/* IDRIVE RESTART answered OK: the head unit goes down. */
void restartHeadUnit(UiController &ui, int resultKind);
/* Once per request cycle: the result screen when the time limit passed. */
void restartPoll(UiController &ui, uint64_t nowMs);
/* The dialog over the list (built by the caller). */
void restartView(const UiController &ui, UiView &v);

} // namespace gui
} // namespace nbt

#endif
