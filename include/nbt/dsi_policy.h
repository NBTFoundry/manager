// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_DSI_POLICY_H
#define NBT_DSI_POLICY_H

/* The iDrive DSI services an application may use (capability `dsi`, bridge
 * 1.19), declared in its signed package as one `bridge-dsi=` line
 * (docs/dsi-bridge.md):
 *
 *   <role>.<interface>:<major>.<minor>:<requests>:<notifications>[,...]
 *
 * 1-6 rules in ascending byte order of `<role>.<interface>`, each name once:
 * role and interface 1-40 letters, digits or `_`; not
 * MOSTSubSystem.DSYSMOSTServer (capability `most` has it). The version is the
 * one the manager's client asks for, each part a decimal number below 256
 * without leading zeros. Requests and notifications are `-` (none) or 1-8
 * items joined by `+`, each a number in lowercase hex without leading zeros
 * (at most 8 digits) or a range `<first>-<last>` (first < last), ascending
 * and apart. Only those requests reach iDrive and only those notifications
 * are asked for; what the service sends the client comes back as it is.
 * Shown to the driver as "send car commands" and "read car data"
 * (docs/permissions.md). Allocation free. */

#include <stdint.h>

#define NBT_DSI_POLICY_MAX 320 /* text bytes, without the terminator */
#define NBT_DSI_RULES 6
#define NBT_DSI_RANGES 8
#define NBT_DSI_NAME_PART_MAX 40
#define NBT_DSI_NAME_MAX (2 * NBT_DSI_NAME_PART_MAX + 1) /* role.interface */

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint8_t count;
    uint32_t first[NBT_DSI_RANGES], last[NBT_DSI_RANGES];
} nbt_dsi_ids;

typedef struct {
    char name[NBT_DSI_NAME_MAX + 1]; /* role.interface */
    uint8_t role_length;             /* bytes of the role, before the dot */
    uint8_t major, minor;
    nbt_dsi_ids requests, notifications;
} nbt_dsi_rule;

typedef struct {
    unsigned count;
    nbt_dsi_rule rules[NBT_DSI_RULES];
} nbt_dsi_policy;

/* 0 for a valid, canonical policy (`out` may be NULL to validate only). */
int nbt_dsi_policy_parse(const char *text, nbt_dsi_policy *out);
/* The rule of `role.interface` (its `n` bytes), or NULL. */
const nbt_dsi_rule *nbt_dsi_policy_find(const nbt_dsi_policy *policy, const char *name,
                                        unsigned long n);
/* Whether the rule lets the application send this request. */
int nbt_dsi_rule_allows_request(const nbt_dsi_rule *rule, uint32_t id);
/* Whether the rule lets the application ask for this notification. */
int nbt_dsi_rule_allows_notification(const nbt_dsi_rule *rule, uint32_t id);

#ifdef __cplusplus
}
#endif

#endif
