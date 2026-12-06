// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_GUI_STATUS_UPDATE_HPP
#define NBT_GUI_STATUS_UPDATE_HPP
#include "nbt/gui/ui_controller.hpp"
namespace nbt {
namespace gui {
void updateUiStatus(UiController &ui);
/* A phone's update run with packages still to come after the reviewed one. */
bool runPending(const UiController &ui);
} // namespace gui
} // namespace nbt
#endif
