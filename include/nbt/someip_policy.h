// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_SOMEIP_POLICY_H
#define NBT_SOMEIP_POLICY_H

/* The SOME/IP services an application may call on the car's control units
 * (capability `someip`, bridge 1.18), declared in its signed package as one
 * `bridge-someip=` line (docs/someip-bridge.md):
 *
 *   <unit>:<service>:<methods>[,...]
 *
 * 1-8 rules in ascending order of unit and service, each pair once. Units:
 * `kombi` (the Supra's instrument cluster). The service is 4 lowercase hex
 * digits (not ffff); the methods `*` (0000-7fff) or 1-8 items joined by `+`,
 * each 4 lowercase hex digits below 8000 or a range `<first>-<last>`
 * (first < last), ascending and apart. Only requests to those methods leave
 * the head unit; what the unit answers on the connection comes back as it
 * is. Sends to the car: shown to the driver as "send car commands"
 * (docs/permissions.md). Allocation free. */

#include <stdint.h>

#define NBT_SOMEIP_POLICY_MAX 160 /* text bytes, without the terminator */
#define NBT_SOMEIP_RULES 8
#define NBT_SOMEIP_RANGES 8
#define NBT_SOMEIP_UNIT_KOMBI 0u
#define NBT_SOMEIP_UNITS 1u

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint8_t unit; /* NBT_SOMEIP_UNIT_* */
    uint8_t ranges;
    uint16_t service;
    uint16_t first[NBT_SOMEIP_RANGES], last[NBT_SOMEIP_RANGES];
} nbt_someip_rule;

typedef struct {
    unsigned count;
    nbt_someip_rule rules[NBT_SOMEIP_RULES];
} nbt_someip_policy;

/* 0 for a valid, canonical policy (`out` may be NULL to validate only). */
int nbt_someip_policy_parse(const char *text, nbt_someip_policy *out);
/* Whether the policy names the unit at all. */
int nbt_someip_policy_has_unit(const nbt_someip_policy *policy, unsigned unit);
/* Whether a request to this method of this service of the unit is allowed. */
int nbt_someip_policy_allows(const nbt_someip_policy *policy, unsigned unit, uint16_t service,
                             uint16_t method);
/* NBT_SOMEIP_UNIT_* of the name's `n` bytes, or -1. */
int nbt_someip_unit_find(const char *name, unsigned long n);
/* The unit's name, or NULL. */
const char *nbt_someip_unit_name(unsigned unit);

#ifdef __cplusplus
}
#endif

#endif
