// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_TAP_POLICY_H
#define NBT_TAP_POLICY_H

/* The datagrams an application may get copies of (capability `tap`, bridge
 * 1.21), declared in its signed package as one `bridge-tap=` line:
 *
 *   udp:<port>@<interface>[,...]
 *
 * 1-4 rules for distinct port and interface pairs: ports 1-65535 (canonical
 * decimal), interfaces 1-15 characters `[a-z][a-z0-9]*` (the head unit's
 * own, such as vlan73). The host copies UDP datagrams to that port arriving
 * on that interface while the application runs (docs/tap-bridge.md).
 * Allocation free. */

#include <stdint.h>

#define NBT_TAP_POLICY_MAX 96 /* text bytes, without the terminator */
#define NBT_TAP_POLICY_RULES 4
#define NBT_TAP_IFNAME_MAX 15

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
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
