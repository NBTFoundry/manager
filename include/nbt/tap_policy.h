// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_TAP_POLICY_H
#define NBT_TAP_POLICY_H

/* The traffic an application may get copies of (capability `tap`, bridge
 * 1.21), declared in its signed package as one `bridge-tap=` line:
 *
 *   <udp|tcp>:<port>@<interface>[,...]
 *
 * 1-4 distinct rules: ports 1-65535 (canonical decimal), interfaces 1-15
 * characters `[a-z][a-z0-9]*` (the head unit's own, such as vlan73). While
 * the application runs, the host copies what goes to that port on that
 * interface, in or out: a `udp` rule's datagrams (their payload), a `tcp`
 * rule's segments (each Ethernet frame whole) (docs/tap-bridge.md).
 * Allocation free. */

#include <stdint.h>

#define NBT_TAP_POLICY_MAX 96 /* text bytes, without the terminator */
#define NBT_TAP_POLICY_RULES 4
#define NBT_TAP_IFNAME_MAX 15

#ifdef __cplusplus
extern "C" {
#endif

#define NBT_TAP_TCP 6
#define NBT_TAP_UDP 17

typedef struct {
    uint8_t protocol; /* NBT_TAP_UDP or NBT_TAP_TCP */
    uint16_t port;
    char ifname[NBT_TAP_IFNAME_MAX + 1];
} nbt_tap_rule;

typedef struct {
    unsigned count;
    nbt_tap_rule rules[NBT_TAP_POLICY_RULES];
} nbt_tap_policy;

/* 0 for a valid, canonical policy (`out` may be NULL to validate only). */
int nbt_tap_policy_parse(const char *text, nbt_tap_policy *out);

#ifdef __cplusplus
}
#endif

#endif
