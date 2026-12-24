// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_GUI_STATUS_UPDATE_HPP
#define NBT_GUI_STATUS_UPDATE_HPP
#include "nbt/gui/ui_controller.hpp"
namespace nbt {
namespace gui {
void updateUiStatus(UiController &ui);
/* A phone's package arrives or waits for its answer, seen from a result: it
 * takes the screen, except the one that result is about. */
bool packageWaits(const UiController &ui, const WorkerStatus &s);
/* A phone's update run with packages still to come after the reviewed one. */
bool runPending(const UiController &ui);
} // namespace gui
} // namespace nbt
#endif
