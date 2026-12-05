// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_WIFI_WIRE_H
#define NBT_WIFI_WIRE_H
/* Bridge capability `wifi` (bridge 1.21): what a phone needs to join the
 * car's Wi-Fi, from the manager (docs/wifi-bridge.md). AF_UNIX SOCK_DGRAM on
 * NBT_WIFI_FD (17). A datagram is a 4-byte header, then its payload:
 *
 *   version (1), kind, network, argument
 *
 * application -> manager
 *   ASK   network NBT_WIFI_HOTSPOT or NBT_WIFI_DIRECT; no payload,
 *         argument 0
 * manager -> application
 *   AP    the answer for that network, argument NBT_WIFI_UP or
 *         NBT_WIFI_DOWN, payload:
 *           ssid length (0-32), ssid
 *           passphrase count (0-2), each: length (8-63), passphrase
 *           bssid (6 bytes, zero when unknown)
 *           IPv4 address (4 bytes, network order, zero when down)
 *           interface name length (1-15), interface name
 *         An empty SSID or no passphrase: the car keeps none the manager
 *         can read. A second passphrase is an older one the car may still
 *         run (the CarPlay hotspot's two configuration files).
 *
 * Allocation free. */
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define NBT_WIFI_WIRE_VERSION 1u
#define NBT_WIFI_WIRE_HEADER 4u
#define NBT_WIFI_WIRE_MAX 256u
#define NBT_WIFI_SSID_MAX 32u
#define NBT_WIFI_PASS_MAX 63u
#define NBT_WIFI_PASSES 2u
#define NBT_WIFI_IFNAME_MAX 15u
/* Kinds. */
#define NBT_WIFI_ASK 0x01u
#define NBT_WIFI_AP 0x81u
/* Networks. */
#define NBT_WIFI_HOTSPOT 0u /* the CarPlay hotspot, uap0 */
#define NBT_WIFI_DIRECT 1u  /* the Wi-Fi Direct group, wfd0 */
/* AP's argument. */
#define NBT_WIFI_DOWN 0u /* its interface has no address */
#define NBT_WIFI_UP 1u
typedef struct {
    uint8_t network;
    uint8_t up;
    char ssid[NBT_WIFI_SSID_MAX + 1];
    uint8_t passes;
    char pass[NBT_WIFI_PASSES][NBT_WIFI_PASS_MAX + 1];
    uint8_t bssid[6];
    uint8_t ip[4];
    char ifname[NBT_WIFI_IFNAME_MAX + 1];
} nbt_wifi_ap;
/* ASK's datagram for `network`: its length, or -1. */
int nbt_wifi_wire_ask(uint8_t network, uint8_t *out, size_t capacity);
/* AP's datagram for `ap`: its length, or -1 (an invalid answer, or
 * `capacity` too small). */
int nbt_wifi_wire_answer(const nbt_wifi_ap *ap, uint8_t *out, size_t capacity);
/* 0 with the kind and network (and, for AP, `ap` filled when not NULL), or -1
 * for a datagram that breaks the rules above. */
int nbt_wifi_wire_decode(const uint8_t *data, size_t size, uint8_t *kind, uint8_t *network,
                         nbt_wifi_ap *ap);
#ifdef __cplusplus
}
#endif
#endif
