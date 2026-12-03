// SPDX-License-Identifier: MPL-2.0
/* An application's hold (capability `hold`) at the plugin's polls: its request
 * from the relay, its answers, and BACK kept from iDrive while it holds
 * (nbt/gui/hmi_hold.hpp, HeldBack). */
#ifndef NBT_PLUGIN_APP_HOLD_POLL_HPP
#define NBT_PLUGIN_APP_HOLD_POLL_HPP

#include "nbt/gui/hmi_hold.hpp"

#include <stdint.h>

namespace nbt {
namespace plugin {

/* Tells the application `answer`: `held` or `aside`. */
void answerApp(const char *name, gui::AppAnswer answer);
/* One poll; `manager`: the manager's own hold is in use. Returns the focus
 * events for the application's hold; `open`: the manager opens in its place. */
unsigned pollAppHold(gui::AppHold &hold, bool manager, uint64_t nowMs, bool &open);
/* Forgets a pending opening (iDrive not answering, the plugin's end). */
void resetAppHoldPoll();

} // namespace plugin
} // namespace nbt

#endif
