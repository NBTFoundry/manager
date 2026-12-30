// SPDX-License-Identifier: MPL-2.0
/* Applications of ours coming back after what took the screen has passed, at
 * the plugin's polls (nbt/gui/app_return.hpp): one tracker for every
 * application, whether the manager showed it or it holds iDrive itself. */
#ifndef NBT_PLUGIN_APP_RETURN_POLL_HPP
#define NBT_PLUGIN_APP_RETURN_POLL_HPP

#include "nbt/gui/app_return.hpp"
#include "nbt/gui/hmi_hold.hpp"

#include <stdint.h>

namespace nbt {
namespace plugin {

/* The manager was sent aside: the GUI names the application it paused, if
 * any, within the next polls. */
void appReturnAside(uint64_t nowMs);
void appReturnLeft(const char *app, gui::ReturnKind kind, gui::ReturnCause cause, uint64_t nowMs);
/* The driver opened the manager or an application took iDrive: none returns. */
void appReturnCancel();
/* A kept application was resumed (nbt/gui/brief_aside.hpp): none returns. */
void appReturnResumed();
/* One poll. `busy`: the car needs the screen. `manager`: the GUI is running
 * or opening. The hold supplies the currently focused iDrive state.
 * An application shown by the manager comes back through `open` (the manager
 * opens and starts it again); one holding iDrive is held again and shown. */
void pollAppReturn(gui::AppHold &appHold, const gui::HmiHold &hold, uint64_t now, bool busy,
                   bool manager, uint64_t choiceMs, uint64_t maybeMs, bool (*open)());

} // namespace plugin
} // namespace nbt

#endif
