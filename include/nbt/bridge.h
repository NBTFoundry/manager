// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_BRIDGE_H
#define NBT_BRIDGE_H

#include <stddef.h>
#include <stdint.h>

/* Bounded, allocation-free declarations. Unknown optional capabilities are
 * valid, so an older implementation can grant only the intersection. */
#define NBT_BRIDGE_CAPS_MAX 255
#define NBT_BRIDGE_NAME_MAX 24
#define NBT_BRIDGE_VERSIONS_MAX 2
/* Equal to NBT_MOST_POLICY_MAX (include/nbt/most_policy.h). */
#define NBT_BRIDGE_MOST_MAX 640
/* Equal to NBT_FILES_POLICY_MAX (include/nbt/files_policy.h). */
#define NBT_BRIDGE_FILES_MAX 160
/* Equal to NBT_CDS_POLICY_MAX (include/nbt/cds_policy.h). */
#define NBT_BRIDGE_CDS_MAX 255
/* Equal to NBT_NET_POLICY_MAX (include/nbt/net_policy.h). */
#define NBT_BRIDGE_NET_MAX 96
/* Equal to NBT_DIAG_POLICY_MAX (include/nbt/diag_policy.h). */
#define NBT_BRIDGE_DIAG_MAX 160
/* Equal to NBT_SOMEIP_POLICY_MAX (include/nbt/someip_policy.h). */
#define NBT_BRIDGE_SOMEIP_MAX 160
/* Equal to NBT_DSI_POLICY_MAX (include/nbt/dsi_policy.h). */
#define NBT_BRIDGE_DSI_MAX 320
/* Equal to NBT_TAP_POLICY_MAX (include/nbt/tap_policy.h). */
#define NBT_BRIDGE_TAP_MAX 96
/* Formatted requirement: three lines of at most 300 bytes, then the MOST,
 * files, car-data, network, diagnostics, SOME/IP, DSI and tap lines. */
#define NBT_BRIDGE_TEXT_MAX 3120

typedef struct {
    uint16_t major, minor;
    char uses[NBT_BRIDGE_CAPS_MAX + 1];
    char optional[NBT_BRIDGE_CAPS_MAX + 1];
    /* The MOST policy (capability `most`), or empty. Only with `most` declared. */
    char most[NBT_BRIDGE_MOST_MAX + 1];
    /* The files policy (capability `files`, bridge 1.5), or empty. Only with
     * `files` declared. */
    char files[NBT_BRIDGE_FILES_MAX + 1];
    /* The car data it reads (capability `car-data`, bridge 1.6), or empty.
     * Only with `car-data` declared. */
    char cds[NBT_BRIDGE_CDS_MAX + 1];
    /* The packet-filter rules it needs (capability `net`, bridge 1.6), or
     * empty. Only with `net` declared. */
    char net[NBT_BRIDGE_NET_MAX + 1];
    /* The control units and request classes it may use (capability `diag`,
     * bridge 1.8), or empty. Only with `diag` declared. */
    char diag[NBT_BRIDGE_DIAG_MAX + 1];
    /* The SOME/IP services it may call (capability `someip`, bridge 1.18), or
     * empty. Only with `someip` declared. */
    char someip[NBT_BRIDGE_SOMEIP_MAX + 1];
    /* The iDrive DSI services it may use (capability `dsi`, bridge 1.19), or
     * empty. Only with `dsi` declared. */
    char dsi[NBT_BRIDGE_DSI_MAX + 1];
    /* The datagrams it may get copies of (capability `tap`, bridge 1.21), or
     * empty. Only with `tap` declared. */
    char tap[NBT_BRIDGE_TAP_MAX + 1];
} nbt_bridge_requirement;

/* The oldest bridge 1 minor this manager runs (nbt_bridge_current): an
 * application declaring an older one is disabled until updated
 * (docs/app-bridge.md, "Versions"). One declaring none still runs. */
#define NBT_BRIDGE_OLDEST_MINOR 5

typedef struct {
    uint16_t major, minor;
    /* A provider's oldest served minor of this major (0: all of them). Release
     * lines cannot state it: the worker's own provider sets it. */
    uint16_t oldest;
    char caps[NBT_BRIDGE_CAPS_MAX + 1];
} nbt_bridge_version;

typedef struct {
    unsigned count;
    nbt_bridge_version versions[NBT_BRIDGE_VERSIONS_MAX];
} nbt_bridge_provider;

int nbt_bridge_version_parse(const char *text, uint16_t *major, uint16_t *minor);
int nbt_bridge_caps_valid(const char *text);
void nbt_bridge_caps_without(const char *caps, const char *name, char out[NBT_BRIDGE_CAPS_MAX + 1]);
int nbt_bridge_cap_has(const char *list, const char *name);
/* Optional ordered fields: <prefix>bridge, bridge-uses, bridge-optional, then
 * bridge-most when the application declares `most` (required then), then
 * bridge-files when it declares `files` (required then; bridge 1.5 or later),
 * then bridge-cds and bridge-net when it declares `car-data` and `net`
 * (required then; bridge 1.6 or later), then bridge-diag when it declares
 * `diag` (required then; bridge 1.8 or later).
 * nbt_field consumes input in place. Missing bridge means no dependency. */
int nbt_bridge_requirement_parse(char **text, const char *prefix, nbt_bridge_requirement *out);
/* 1 when `value` is a valid declaration (as parsed), else 0. */
int nbt_bridge_requirement_valid(const nbt_bridge_requirement *value);
int nbt_bridge_requirement_format(const nbt_bridge_requirement *value, const char *prefix,
                                  char *out, size_t size);
/* Release line: bridge=<major>.<minor>|<comma separated capabilities>.
 * Majors must increase; no duplicates, at most current and previous major. */
int nbt_bridge_provider_add(nbt_bridge_provider *out, const char *text);
void nbt_bridge_current(nbt_bridge_provider *out);
/* Required version/capabilities must be served, and the declared minor be no
 * older than the served major's oldest. Optional ones are intersected.
 * available == NULL checks implementation (install); otherwise checks runtime
 * availability as well. Grants never include undeclared capabilities. A MOST
 * policy needs a served `most` even when the capability is optional: only
 * such a manager can store and enforce it; a files policy likewise needs a
 * served `files`. */
int nbt_bridge_check(const nbt_bridge_requirement *need, const nbt_bridge_provider *provider,
                     const char *available, nbt_bridge_version *grant, char *error, unsigned size);
/* Status wire line: canonical uint64, space, 1..24 printable ASCII, newline.
 * Parsing is length based; embedded NULs and trailing bytes are rejected. */
#define NBT_BRIDGE_STATUS_MAX 24
#define NBT_BRIDGE_STATUS_LINE_MAX (20 + 1 + NBT_BRIDGE_STATUS_MAX + 1)
int nbt_bridge_status_parse(const char *line, size_t length, uint64_t *sequence,
                            char text[NBT_BRIDGE_STATUS_MAX + 1]);
int nbt_bridge_status_format(uint64_t sequence, const char *text, char *out, size_t size);
#endif
