// SPDX-License-Identifier: MPL-2.0
#include "nbt/tap_policy.h"

#include <string.h>

namespace {

// Canonical decimal 1-65535 up to `end`.
bool parsePort(const char *text, const char *end, uint16_t *out) {
    const size_t n = static_cast<size_t>(end - text);
    if (!n || n > 5 || text[0] == '0') {
        return false;
    }
    unsigned long value = 0;
    for (const char *p = text; p < end; ++p) {
        if (*p < '0' || *p > '9') {
            return false;
        }
        value = value * 10 + static_cast<unsigned long>(*p - '0');
    }
    if (value > 65535) {
        return false;
    }
    *out = static_cast<uint16_t>(value);
    return true;
}

bool parseInterface(const char *text, const char *end, char out[NBT_TAP_IFNAME_MAX + 1]) {
    const size_t n = static_cast<size_t>(end - text);
    if (!n || n > NBT_TAP_IFNAME_MAX || text[0] < 'a' || text[0] > 'z') {
        return false;
    }
    for (const char *p = text; p < end; ++p) {
        if (!((*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9'))) {
            return false;
        }
    }
    memcpy(out, text, n);
    out[n] = 0;
    return true;
}

} // namespace

int nbt_tap_policy_parse(const char *text, nbt_tap_policy *out) {
    nbt_tap_policy policy;
    memset(&policy, 0, sizeof(policy));
    if (!text || !text[0] || strlen(text) > NBT_TAP_POLICY_MAX) {
        return -1;
    }
    for (const char *p = text;;) {
        const char *comma = strchr(p, ',');
        const char *end = comma ? comma : p + strlen(p);
        const char *at = static_cast<const char *>(memchr(p, '@', static_cast<size_t>(end - p)));
        if (policy.count == NBT_TAP_POLICY_RULES || end - p < 4 ||
            (strncmp(p, "udp:", 4) && strncmp(p, "tcp:", 4)) || !at) {
            return -1;
        }
        nbt_tap_rule &rule = policy.rules[policy.count];
        rule.protocol = p[0] == 'u' ? NBT_TAP_UDP : NBT_TAP_TCP;
        if (!parsePort(p + 4, at, &rule.port) || !parseInterface(at + 1, end, rule.ifname)) {
            return -1;
        }
        for (unsigned i = 0; i < policy.count; ++i) {
            if (policy.rules[i].protocol == rule.protocol && policy.rules[i].port == rule.port &&
                !strcmp(policy.rules[i].ifname, rule.ifname)) {
                return -1;
            }
        }
        ++policy.count;
        if (!comma) {
            break;
        }
        p = comma + 1;
    }
    if (out) {
        *out = policy;
    }
    return 0;
}
