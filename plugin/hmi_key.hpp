// SPDX-License-Identifier: MPL-2.0
/* A phone's opening over iDrive's welcome screen (plugin/hmi_key.cpp). iDrive
 * keeps that screen until it gets a key, and Bluetooth waits for it (car,
 * 0.19.0); the manager keeps every key while it is shown. So the capture shim,
 * loaded into iDrive like the plugin, hands iDrive one MENU press, as the
 * driver would: iDrive goes on to its menu under the manager. */
#ifndef NBT_PLUGIN_HMI_KEY_HPP
#define NBT_PLUGIN_HMI_KEY_HPP

namespace nbt {
namespace plugin {

/* The manager has just been shown over iDrive's `screen`. */
void shownOver(int screen);

/* The knob's instance and its MENU slot: manager/controller.conf's
 * knob_instance and knob_menu_slot when the file has the NBTCTL1 tag, else 03
 * and 0 (nbt/controller_config.h). For the host tests. */
void menuKey(const char *text, unsigned long size, unsigned *instance, unsigned *slot);

} // namespace plugin
} // namespace nbt

#endif
