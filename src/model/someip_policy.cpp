// SPDX-License-Identifier: MPL-2.0
#include "nbt/someip_policy.h"

#include <string.h>

namespace {

const char *const kUnits[NBT_SOMEIP_UNITS] = {"kombi"};

/* Exactly 4 lowercase hex digits at `p`. */
bool hex4(const char *p, const char *end, uint16_t *out) {
    if (end - p < 4) {
        return false;
    }
    unsigned value = 0;
    for (int i = 0; i < 4; ++i) {
        const char c = p[i];
        const unsigned digit = c >= '0' && c <= '9'   ? static_cast<unsigned>(c - '0')
                               : c >= 'a' && c <= 'f' ? static_cast<unsigned>(c - 'a' + 10)
                                                      : 16u;
        if (digit > 15) {
            return false;
        }
        value = value << 4 | digit;
    }
    *out = static_cast<uint16_t>(value);
    return true;
}

/* `<methods>` from p to end into the rule. */
bool parseMethods(const char *p, const char *end, nbt_someip_rule *rule) {
    if (end - p == 1 && *p == '*') {
        rule->ranges = 1;
        rule->first[0] = 0;
        rule->last[0] = 0x7FFF;
        return true;
    }
    rule->ranges = 0;
    for (;;) {
        uint16_t first, last;
        if (rule->ranges == NBT_SOMEIP_RANGES || !hex4(p, end, &first) || first > 0x7FFF) {
            return false;
        }
        p += 4;
        last = first;
        if (p < end && *p == '-') {
            if (!hex4(p + 1, end, &last) || last > 0x7FFF || last <= first) {
                return false;
            }
            p += 5;
        }
        // Ascending and apart: never touching the previous item.
        if (rule->ranges && first <= rule->last[rule->ranges - 1] + 1u) {
            return false;
        }
        rule->first[rule->ranges] = first;
        rule->last[rule->ranges] = last;
        ++rule->ranges;
        if (p == end) {
            return true;
        }
        if (*p++ != '+') {
            return false;
        }
    }
}

bool parseRule(const char *p, const char *end, nbt_someip_rule *rule) {
    const char *colon = static_cast<const char *>(memchr(p, ':', static_cast<size_t>(end - p)));
    if (!colon) {
        return false;
    }
    const int unit = nbt_someip_unit_find(p, static_cast<unsigned long>(colon - p));
    p = colon + 1;
    uint16_t service;
    if (unit < 0 || !hex4(p, end, &service) || service == 0xFFFF || end - p < 6 || p[4] != ':') {
        return false;
    }
    rule->unit = static_cast<uint8_t>(unit);
    rule->service = service;
    return parseMethods(p + 5, end, rule);
}

} // namespace

int nbt_someip_policy_parse(const char *text, nbt_someip_policy *out) {
    nbt_someip_policy policy;
    if (!text || !memchr(text, 0, NBT_SOMEIP_POLICY_MAX + 1) || !*text) {
        return -1;
    }
    memset(&policy, 0, sizeof(policy));
    for (const char *p = text;;) {
        const char *comma = strchr(p, ',');
        const char *end = comma ? comma : p + strlen(p);
        nbt_someip_rule rule;
        if (policy.count == NBT_SOMEIP_RULES || !parseRule(p, end, &rule)) {
            return -1;
        }
        if (policy.count) {
            const nbt_someip_rule &before = policy.rules[policy.count - 1];
            if (rule.unit < before.unit ||
                (rule.unit == before.unit && rule.service <= before.service)) {
                return -1;
            }
        }
        policy.rules[policy.count++] = rule;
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

int nbt_someip_policy_has_unit(const nbt_someip_policy *policy, unsigned unit) {
    for (unsigned i = 0; policy && i < policy->count && i < NBT_SOMEIP_RULES; ++i) {
        if (policy->rules[i].unit == unit) {
            return 1;
        }
    }
    return 0;
}

int nbt_someip_policy_allows(const nbt_someip_policy *policy, unsigned unit, uint16_t service,
                             uint16_t method) {
    for (unsigned i = 0; policy && i < policy->count && i < NBT_SOMEIP_RULES; ++i) {
        const nbt_someip_rule &rule = policy->rules[i];
        if (rule.unit != unit || rule.service != service) {
            continue;
        }
        for (unsigned r = 0; r < rule.ranges && r < NBT_SOMEIP_RANGES; ++r) {
            if (method >= rule.first[r] && method <= rule.last[r]) {
                return 1;
            }
        }
    }
    return 0;
}

int nbt_someip_unit_find(const char *name, unsigned long n) {
    for (unsigned i = 0; name && i < NBT_SOMEIP_UNITS; ++i) {
        if (strlen(kUnits[i]) == n && !memcmp(kUnits[i], name, n)) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

const char *nbt_someip_unit_name(unsigned unit) {
    return unit < NBT_SOMEIP_UNITS ? kUnits[unit] : NULL;
}
