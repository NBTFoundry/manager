// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <string.h>
namespace nbt {
namespace kombi {
// CDS supplies either an unsigned status or an object containing just that
// status. The relay accepts printable ASCII, so only spaces separate tokens.
// Unknown input must never authorize taking or clearing a display.
inline int navigationStatus(const char *p) {
    if (!p) {
        return -1;
    }
    const auto spaces = [&]() {
        while (*p == ' ') {
            ++p;
        }
    };
    spaces();
    const bool object = *p == '{';
    if (object) {
        ++p;
        spaces();
        const char key[] = "\"guidanceStatus\"";
        if (strncmp(p, key, sizeof(key) - 1)) {
            return -1;
        }
        p += sizeof(key) - 1;
        spaces();
        if (*p++ != ':') {
            return -1;
        }
        spaces();
    }
    if (*p < '0' || *p > '9' || (*p == '0' && p[1] >= '0' && p[1] <= '9')) {
        return -1;
    }
    int value = 0;
    while (*p >= '0' && *p <= '9') {
        value = value * 10 + (*p++ - '0');
        if (value > 65535) {
            return -1;
        }
    }
    spaces();
    if (object) {
        if (*p++ != '}') {
            return -1;
        }
        spaces();
    }
    return *p ? -1 : value;
}
} // namespace kombi
} // namespace nbt
