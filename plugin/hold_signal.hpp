// SPDX-License-Identifier: MPL-2.0
/* The plugin's signals to the manager GUI (nbt/gui/hmi_hold.hpp), with the
 * keep marker of a short display's aside written first (nbt/gui/brief_aside.hpp). */
#ifndef NBT_PLUGIN_HOLD_SIGNAL_HPP
#define NBT_PLUGIN_HOLD_SIGNAL_HPP

#include "nbt/gui/brief_aside.hpp"
#include "nbt/gui/hmi_hold.hpp"

namespace nbt {
namespace plugin {

void signalGui(gui::HoldSignal signal, gui::HoldKeep keep = gui::KeepNone);
/* The signals for one poll's HoldAction bits: an aside (kept or not), a show
 * (or a kept application's resume) and a pause. */
void signalHoldActions(unsigned actions);

} // namespace plugin
} // namespace nbt

#endif
