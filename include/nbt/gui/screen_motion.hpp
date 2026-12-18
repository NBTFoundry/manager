// SPDX-License-Identifier: MPL-2.0
/* What a screen does by itself: where it comes in from, the bar that drains
 * while it waits to close, the result that closes after a while. */
#ifndef NBT_GUI_SCREEN_MOTION_HPP
#define NBT_GUI_SCREEN_MOTION_HPP

#include "nbt/gui/ui_controller.hpp"

namespace nbt {
namespace gui {

/* How deep in the menus `ui`'s screen is: the list 0, what it opens 1, and
 * so on. A deeper screen comes in from the right, a less deep one from the
 * left, one as deep at once (the kit's Page::depth). */
int screenDepth(const UiController &ui);

/* The view's depth and its draining bar: the pairing's time left, the
 * seconds before an install's result closes. */
void screenMotion(const UiController &ui, UiView &view);

/* An install's result closes by itself kResultCloseMs after it showed,
 * unless a key said to keep it (UiController::resultStay). */
bool resultCloses(const UiController &ui);
/* True once that time has passed: the push that closes it is due. */
bool resultCloseDue(const UiController &ui, uint64_t nowMs);

} // namespace gui
} // namespace nbt

#endif
