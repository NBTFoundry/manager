// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_WORKER_ACCESS_POINT_HPP
#define NBT_WORKER_ACCESS_POINT_HPP

#include "nbt/worker/wifi_direct_controller.hpp"

#include <stddef.h>
#include <stdint.h>

namespace nbt {
namespace worker {

/* The only Wi-Fi of the NBT (uap0, Marvell 88W8688, docs/original-nbt.md) and the EntryNav2
 * (wlan0, docs/entrynav2.md): iDrive's WLAN access point, which only iDrive switches on. On
 * the NBT its name and WPA passphrase come from the unit's own Marvell uAP tool
 * (platform::Unit::apTool): `sys_cfg_ssid` and `sys_cfg_wpa_passphrase`, which only read when
 * given no value; on the EntryNav2 from hostapd's configuration (apConfig). Never logged. */

/* The interface whose credentials can be read; NULL: none on this unit (tests:
 * NBT_TEST_AP_IFACE). */
const char *accessPointInterface();

/* The value of the tool's line "<label> = <value>" in `text`, at most `capacity` - 1
 * bytes; false when it has no such line. */
bool accessPointField(const char *text, size_t size, const char *label, char *out, size_t capacity);

/* The value of `name=` in hostapd's configuration `text` (the last one counts, as for hostapd),
 * at most `capacity` - 1 bytes; false when it has none or it is longer. */
bool accessPointSetting(const char *text, size_t size, const char *name, char *out,
                        size_t capacity);

/* Reads the access point's live name and WPA passphrase through the unit's
 * Marvell uAP tool by `deadlineMs`, or from hostapd's configuration; false when this unit has
 * neither, or either read failed or was invalid. Passphrase is never logged. */
bool accessPointCredentials(uint64_t deadlineMs, char ssid[kWifiSsidMax + 1],
                            char pass[kWifiPassMax + 1]);

/* What the logs may show of the access point (never its name or passphrase). */
struct AccessPointDetails {
    unsigned channel;  // 0: unread
    char mode[12];     // channel selection: "Manual", "ACS"
    char bss[12];      // "started", "stopped"
    char protocol[24]; // "No security", "WPA2", "WPA/WPA2", ...
    char cipher[24];   // pairwise: "AES CCMP", "TKIP", ...
};

/* Reads `out` through the tool (`sys_cfg_channel`, `sys_cfg_bss_status`,
 * `sys_cfg_protocol`, `sys_cfg_cipher`) by `deadlineMs`; a field that did not read is
 * left empty. False when this unit has no tool or nothing read. */
bool accessPointDetails(uint64_t deadlineMs, AccessPointDetails *out);

/* A Pair a phone session on the access point `iface`: false when it is not up (iDrive's
 * WLAN off); else true, and `out` holds its name and passphrase (managed) when
 * both were read by `deadlineMs`. */
bool accessPointSession(const char *iface, uint64_t deadlineMs, ReadyWifiCredentials *out);

} // namespace worker
} // namespace nbt

#endif
