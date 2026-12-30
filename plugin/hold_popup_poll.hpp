// SPDX-License-Identifier: MPL-2.0
/* The plugin's own popup (event 53, state 18), raised for a hold that iDrive
 * does not answer (nbt/gui/own_popup.hpp). Plugin-safe. */
#ifndef NBT_PLUGIN_HOLD_POPUP_POLL_HPP
#define NBT_PLUGIN_HOLD_POPUP_POLL_HPP

#include "nbt/gui/hmi_hold.hpp"

#include <stdint.h>

namespace bmw {
class PluginApp;
}

namespace nbt {
namespace plugin {

void addPopupHandler(bmw::PluginApp *app);
void raisePopup(bmw::PluginApp *app, uint64_t nowMs);
/* Each poll, before the holds': closes a popup that came too late or that
 * nobody wants, and tells the manager's hold whether it may raise one over
 * iDrive's `screen` (an application's hold is given it). */
void pollPopup(bmw::PluginApp *app, uint64_t nowMs, gui::HmiHold &hold, const gui::AppHold &appHold,
               const gui::IdriveScreen &screen);

} // namespace plugin
} // namespace nbt

#endif
