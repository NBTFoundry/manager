// SPDX-License-Identifier: MPL-2.0
#include "nbt/dsi_policy.h"

#include <string.h>

namespace {

const char kMostName[] = "MOSTSubSystem.DSYSMOSTServer";

bool namePart(const char *p, const char *end) {
    if (p >= end || end - p > NBT_DSI_NAME_PART_MAX) {
        return false;
    }
    for (; p < end; ++p) {
        const char c = *p;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
              c == '_')) {
            return false;
        }
    }
    return true;
}

/* A decimal version part below 256, without leading zeros; advances `p`. */
bool decimal(const char *&p, const char *end, uint8_t *out) {
    unsigned value = 0;
    const char *start = p;
    while (p < end && *p >= '0' && *p <= '9') {
        value = value * 10 + static_cast<unsigned>(*p - '0');
        if (value > 255 || ++p - start > 3) {
            return false;
        }
    }
    if (p == start || (p - start > 1 && *start == '0')) {
        return false;
    }
    *out = static_cast<uint8_t>(value);
    return true;
}

/* A lowercase hex number without leading zeros, at most 8 digits; advances `p`. */
bool hex(const char *&p, const char *end, uint32_t *out) {
    uint32_t value = 0;
    const char *start = p;
    while (p < end) {
        const char c = *p;
        const unsigned digit = c >= '0' && c <= '9'   ? static_cast<unsigned>(c - '0')
                               : c >= 'a' && c <= 'f' ? static_cast<unsigned>(c - 'a' + 10)
                                                      : 16u;
        if (digit > 15) {
            break;
        }
        if (p - start == 8) {
            return false;
        }
        value = value << 4 | digit;
        ++p;
    }
    if (p == start || (p - start > 1 && *start == '0')) {
        return false;
    }
    *out = value;
    return true;
}

/* `-` or the items from p to end. */
bool parseIds(const char *p, const char *end, nbt_dsi_ids *ids) {
    ids->count = 0;
    if (end - p == 1 && *p == '-') {
        return true;
    }
    for (;;) {
        uint32_t first, last;
        if (ids->count == NBT_DSI_RANGES || !hex(p, end, &first)) {
            return false;
        }
        last = first;
        if (p < end && *p == '-') {
            ++p;
            if (!hex(p, end, &last) || last <= first) {
                return false;
            }
        }
        // Ascending and apart: never touching the previous item.
        if (ids->count &&
            (ids->last[ids->count - 1] == 0xFFFFFFFFu || first <= ids->last[ids->count - 1] + 1u)) {
            return false;
        }
        ids->first[ids->count] = first;
        ids->last[ids->count] = last;
        ++ids->count;
        if (p == end) {
            return true;
        }
        if (*p++ != '+') {
            return false;
        }
    }
}

bool parseRule(const char *p, const char *end, nbt_dsi_rule *rule) {
    const char *colon = static_cast<const char *>(memchr(p, ':', static_cast<size_t>(end - p)));
    const char *dot =
        colon ? static_cast<const char *>(memchr(p, '.', static_cast<size_t>(colon - p))) : NULL;
    if (!dot || !namePart(p, dot) || !namePart(dot + 1, colon)) {
        return false;
    }
    const size_t n = static_cast<size_t>(colon - p);
    if (n == sizeof(kMostName) - 1 && !memcmp(p, kMostName, n)) {
        return false;
    }
    memcpy(rule->name, p, n);
    rule->name[n] = 0;
    rule->role_length = static_cast<uint8_t>(dot - p);
    p = colon + 1;
    if (!decimal(p, end, &rule->major) || p == end || *p++ != '.' ||
        !decimal(p, end, &rule->minor) || p == end || *p++ != ':') {
        return false;
    }
    const char *split = static_cast<const char *>(memchr(p, ':', static_cast<size_t>(end - p)));
    return split && parseIds(p, split, &rule->requests) &&
           parseIds(split + 1, end, &rule->notifications);
}

bool allows(const nbt_dsi_ids &ids, uint32_t id) {
    for (unsigned i = 0; i < ids.count && i < NBT_DSI_RANGES; ++i) {
        if (id >= ids.first[i] && id <= ids.last[i]) {
            return true;
        }
    }
    return false;
}

} // namespace

int nbt_dsi_policy_parse(const char *text, nbt_dsi_policy *out) {
    nbt_dsi_policy policy;
    if (!text || !memchr(text, 0, NBT_DSI_POLICY_MAX + 1) || !*text) {
        return -1;
    }
    memset(&policy, 0, sizeof(policy));
    for (const char *p = text;;) {
        const char *comma = strchr(p, ',');
        const char *end = comma ? comma : p + strlen(p);
        if (policy.count == NBT_DSI_RULES || !parseRule(p, end, &policy.rules[policy.count])) {
            return -1;
        }
        if (policy.count &&
            strcmp(policy.rules[policy.count - 1].name, policy.rules[policy.count].name) >= 0) {
            return -1;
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

const nbt_dsi_rule *nbt_dsi_policy_find(const nbt_dsi_policy *policy, const char *name,
                                        unsigned long n) {
    for (unsigned i = 0; policy && name && i < policy->count && i < NBT_DSI_RULES; ++i) {
        const nbt_dsi_rule &rule = policy->rules[i];
        if (strlen(rule.name) == n && !memcmp(rule.name, name, n)) {
            return &rule;
        }
    }
    return NULL;
}

int nbt_dsi_rule_allows_request(const nbt_dsi_rule *rule, uint32_t id) {
    return rule && allows(rule->requests, id) ? 1 : 0;
}

int nbt_dsi_rule_allows_notification(const nbt_dsi_rule *rule, uint32_t id) {
    return rule && allows(rule->notifications, id) ? 1 : 0;
}
