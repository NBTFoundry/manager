// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_WORKER_PHONE_LINK_HPP
#define NBT_WORKER_PHONE_LINK_HPP
#include <stddef.h>
#include <stdint.h>
namespace nbt {
namespace worker {
/* How a phone reaches the car, for the GUI's title row (PROTOCOL.md, PHONE
 * STATUS). USB is exact: its heartbeat (PhoneChannel::ready). Wi-Fi tells the
 * car nothing when a phone leaves, so a phone counts as on it for as long as
 * the phone app keeps the car's network without a request (mobile-app
 * src/car/networkHold.ts, IDLE_RELEASE_MS) after its last signed one. */
static const uint64_t kPhoneWifiLinkMs = 5 * 60 * 1000;
/* "usb", "wifi" or "none". */
const char *phoneLink(bool usbReady, uint64_t wifiHeardMs, uint64_t now);
/* Puts "\tlink=<link>" before a reply's final newline; false when it does not fit. */
bool phoneLinkAppend(char *reply, size_t size, const char *link);
/* When a phone was last heard over Wi-Fi, kept for the next worker (the
 * door's, then the open manager's): 0 when unknown or not from this boot. */
uint64_t phoneHeardRead(const char *path, uint64_t now);
bool phoneHeardWrite(const char *path, uint64_t ms);
} // namespace worker
} // namespace nbt
#endif
