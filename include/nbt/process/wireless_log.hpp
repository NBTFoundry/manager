// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PROCESS_WIRELESS_LOG_HPP
#define NBT_PROCESS_WIRELESS_LOG_HPP

/* Wireless evidence of an application host on the original NBT (docs/original-nbt.md,
 * Wireless log): the access point, the packet filter rule of `net`, BSS_GAP 23.1 and
 * the SPP links, none of which has run on a unit yet. One short line per step,
 *
 *   wireless: +<ms> <area> <event> [key=value ...]
 *
 * <ms> counted from this process's first such line. Each goes to the debug log and,
 * at the host loop's next turn, to the application's own log. Never an SSID, a key or
 * a device address. Nothing on NBT Evo. Thread-safe; at most kWirelessLinesMax lines
 * per process. */

#include <stdint.h>

namespace nbt {
namespace log {
class AppLog;
}
namespace process {

enum { kWirelessLinesMax = 80 };

/* This unit is the original NBT (its access point is read through uaputl). */
bool wirelessLogOn();
void wirelessLog(const char *format, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 1, 2)))
#endif
    ;
/* The lines logged since the last call, as notes of `log` (the host loop). */
void wirelessLogDrain(log::AppLog &log);

/* The name of an original NBT GapErrorCode (23.1: 12 NO_SLC, 13 PAGE_TIMEOUT). */
const char *btGapNbtErrorName(uint32_t nbtErr);
/* "chr", "file", "other" or "absent": what is at `path` (an SPP link). */
const char *wirelessNodeKind(const char *path);

/* The packet filter rule just asked for `app` on `iface`:`port` (`added`: 0 from
 * nbt_firewall_app_add, with `error` its errno otherwise), read back from the filter. */
void wirelessPacketFilter(const char *app, const char *iface, unsigned port, int added, int error);

} // namespace process
} // namespace nbt

#endif
