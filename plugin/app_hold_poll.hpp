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
 * events for the application's hold; `open`: the manager opens in its place;
 * `screen`: iDrive's, which the application is shown over when iDrive answers
 * none of those events. */
unsigned pollAppHold(gui::AppHold &hold, bool manager, uint64_t nowMs, bool &open,
                     const gui::IdriveScreen &screen);
/* iDrive came to or left one of the plugin's states (nbt/gui/left_over.hpp). */
void idriveOnOurs(gui::HoldState state, bool focused);
/* At onInit, which may come again after an end that saw no last focus. */
void startAppHoldPoll();
/* Forgets a pending opening (iDrive not answering, the plugin's end). */
void resetAppHoldPoll();
/* iDrive has not answered a focus event for 3 s: both holds dropped, the
 * application told aside, once; true when the manager window must go aside
 * too, so that nothing waits hidden on a hold that never comes. */
bool holdsStuck(gui::HmiHold &hold, gui::AppHold &appHold);

} // namespace plugin
} // namespace nbt

#endif
