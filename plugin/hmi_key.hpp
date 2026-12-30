// SPDX-License-Identifier: MPL-2.0
/* The plugin's requests to the capture shim, loaded into iDrive like it
 * (plugin/hmi_key.cpp). A phone's opening over iDrive's welcome screen: iDrive
 * keeps that screen until it gets a key, and Bluetooth waits for it (car,
 * 0.19.0); the manager keeps every key while it is shown. So the capture shim,
 * loaded into iDrive like the plugin, hands iDrive one MENU press, as the
 * driver would: iDrive goes on to its menu under the manager. */
#ifndef NBT_PLUGIN_HMI_KEY_HPP
#define NBT_PLUGIN_HMI_KEY_HPP

#include "nbt/capture/back.h"

#include <stdint.h>

namespace nbt {
namespace plugin {

/* The manager has just been shown over iDrive's `screen`. */
void shownOver(int screen);
/* Off its welcome screen, when `screen` is it: one MENU press handed to iDrive
 * (an application shown over it too: app_hold_poll.cpp). */
void leaveWelcome(int screen);

/* The knob's instance and its MENU slot: manager/controller.conf's
 * knob_instance and knob_menu_slot when the file has the NBTCTL1 tag, else 03
 * and 0 (nbt/controller_config.h). For the host tests. */
void menuKey(const char *text, unsigned long size, unsigned *instance, unsigned *slot);

/* BACK and OPTION kept from iDrive while an application holds it
 * (nbt/capture/back.h): `keep` renews or ends the shim's keep, with the layout
 * from manager/controller.conf when it begins; a shim older than 0.40.2 keeps
 * BACK alone. The shim's answer (1 BACK down, 0 up, -1 none: an older or
 * observing shim) and *upMs BACK's last release. */
int keepKeys(bool keep, uint64_t *upMs);
/* The knob kept from iDrive while an application is shown over iDrive's own
 * screen (gui::AppHold::overIdrive): renewed or ended as above; a shim older
 * than 0.60.1 lets it through. */
void keepKnob(bool keep);
/* The knob's and the older controller's instances, BACK and OPTION slots from
 * manager/controller.conf (NBTCTL1), else 03, 01, 1 and 2. OPTION is the first
 * slot that is neither MENU nor BACK (nbt/ccs.h). For the host tests. */
void keysLayout(const char *text, unsigned long size, nbt_capture_keys_layout *layout);

} // namespace plugin
} // namespace nbt

#endif
