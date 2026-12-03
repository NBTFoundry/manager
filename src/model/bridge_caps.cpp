// SPDX-License-Identifier: MPL-2.0
// Bridge versions and capability lists (include/nbt/bridge.h).
#include "nbt/bridge.h"

#include <stddef.h>
#include <string.h>

namespace {

bool parseVersionPart(const char *text, size_t n, uint16_t *out) {
    if (!n || n > 5 || (n > 1 && text[0] == '0')) {
        return false;
    }
    unsigned value = 0;
    for (size_t i = 0; i < n; ++i) {
        if (text[i] < '0' || text[i] > '9') {
            return false;
        }
        value = value * 10 + static_cast<unsigned>(text[i] - '0');
    }
    if (value > 65535) {
        return false;
    }
    *out = static_cast<uint16_t>(value);
    return true;
}

} // namespace

int nbt_bridge_version_parse(const char *text, uint16_t *major, uint16_t *minor) {
    if (!text || !major || !minor) {
        return -1;
    }
    const char *dot = strchr(text, '.');
    uint16_t a = 0;
    uint16_t b = 0;
    if (!dot || !parseVersionPart(text, static_cast<size_t>(dot - text), &a) || !a ||
        !parseVersionPart(dot + 1, strlen(dot + 1), &b)) {
        return -1;
    }
    *major = a;
    *minor = b;
    return 0;
}

int nbt_bridge_cap_has(const char *list, const char *name) {
    const size_t n = strlen(name);
    const char *p = list;
    while (*p) {
        const char *end = strchr(p, ',');
        const size_t len = end ? static_cast<size_t>(end - p) : strlen(p);
        if (len == n && !memcmp(p, name, n)) {
            return 1;
        }
        p += len;
        if (*p) {
            ++p;
        }
    }
    return 0;
}

int nbt_bridge_caps_valid(const char *text) {
    if (!text || strlen(text) > NBT_BRIDGE_CAPS_MAX) {
        return 0;
    }
    const char *start = text;
    const char *p = text;
    while (*p) {
        const char *end = strchr(p, ',');
        const char *old = start;
        const size_t n = end ? static_cast<size_t>(end - p) : strlen(p);
        if (!n || n > NBT_BRIDGE_NAME_MAX || *p < 'a' || *p > 'z') {
            return 0;
        }
        for (size_t i = 0; i < n; ++i) {
            const char c = p[i];
            if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) {
                return 0;
            }
        }
        while (old < p) {
            const char *comma = strchr(old, ',');
            if (!comma || (static_cast<size_t>(comma - old) == n && !memcmp(old, p, n))) {
                return 0;
            }
            old = comma + 1;
        }
        if (!end) {
            return 1;
        }
        p = end + 1;
        if (!*p) {
            return 0;
        }
    }
    return 1;
}
