// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_LOG_HEAD_UNIT_HPP
#define NBT_LOG_HEAD_UNIT_HPP

/* What the head unit says about itself, for logs, crash reports and the self
 * test (docs/head-unit-builds.md): its software build, read from the one file
 * that names it, and the files that mark which Wi-Fi software it runs. Read
 * only; nothing here changes the car. Host tests put the car's files under
 * NBT_TEST_CAR_ROOT. */

#include <stddef.h>

namespace nbt {
namespace log {

enum { kFirmwareMax = 47 };

/* The build in /opt/sys/etc/nbt_version.txt, its first line ("NBTevo_Y21432J";
 * EntryNav2: /etc/version, "202306092158"):
 * letters, digits, '_', '.' and '-' only, 1 to kFirmwareMax of them. False
 * when the file is missing, unreadable or holds anything else. The firmware
 * images carry other NBTevo_ strings as constants; only this file names the
 * build. */
bool firmwareVersion(char (&out)[kFirmwareMax + 1]);

enum class Platform { Unknown, Evo, OriginalNbt };

/* NBTevo_...: an NBT Evo. NBT_...: the original NBT (x86, another DSI
 * library). Anything else: unknown. */
Platform firmwarePlatform(const char *version);
/* Whether `version` is a build of the unit this manager is built for
 * (nbt/platform/unit.hpp). */
bool firmwareOfThisUnit(const char *version);

/* The phone's Wi-Fi parts the unit has: Wi-Fi Direct (wifidir_app) and
 * CarPlay (carplay.ini). The 001 software family has neither; the Wi-Fi
 * antenna is only fitted with CarPlay or the hotspot option. */
struct WifiParts {
    bool wifiDirect;
    bool carplay;
};
WifiParts wifiParts();

/* "wifidir_app <12 hex>, wpa_supplicant <12 hex>, libwfdcfg <12 hex>, mdnsd
 * <12 hex>": the start of each file's SHA-1, '-' for one that is missing or
 * unreadable. These files changed in steps between builds (X20511I, Y21432J,
 * Y22292I); the hashes place a Wi-Fi report on one of the steps. */
void wifiFingerprint(char *out, size_t size);

/* The head unit's lines in the worker's log at its start: the build (or why
 * there is none), the Wi-Fi parts and the fingerprint. */
void logHeadUnit();

} // namespace log
} // namespace nbt

#endif
