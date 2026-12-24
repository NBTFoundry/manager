// SPDX-License-Identifier: MPL-2.0
// The cluster's message bodies (display_ip.cpp, its only user).
#ifndef NBT_PROCESS_DISPLAY_IP_BODY_HPP
#define NBT_PROCESS_DISPLAY_IP_BODY_HPP
#include <stdint.h>
namespace nbt {
namespace process {
namespace {
// One next maneuver. Construct its resources and references from scratch.
// No stored routes, lane lists, coordinates or changes to instance ownership.
struct Body {
    uint8_t bytes[320];
    unsigned size;
    Body() : bytes(), size(0) {
        word(200);
    }
    void byte(unsigned v) {
        bytes[size++] = uint8_t(v);
    }
    void half(unsigned v) {
        byte(v >> 8);
        byte(v);
    }
    void word(unsigned v) {
        half(v >> 16);
        half(v);
    }
    void model(unsigned type, unsigned tag, unsigned subtype = 0) {
        word(type << 24);
        byte(subtype ? subtype : type);
        word(0);
        word(tag);
        word(type << 24);
        byte(subtype ? subtype : type);
    }
    void string(const char *text) {
        unsigned n = size;
        word(0);
        half(0xfeff);
        for (unsigned i = 0; text[i] && size < n + 86; i++) {
            unsigned char c = uint8_t(text[i]);
            if (c < 128) {
                half(c);
            } else if (c >= 192) {
                half('?');
            }
        }
        half(0);
        bytes[n + 3] = uint8_t(size - n - 4);
    }
};
unsigned direction(unsigned turn) {
    if (turn <= 2) {
        return 1;
    }
    if (turn <= 6) {
        return 2 + (turn % 2 == 0);
    }
    if (turn <= 8) {
        return turn - 1;
    }
    if (turn <= 10) {
        return turn - 5;
    }
    if (turn <= 12) {
        return turn - 3;
    }
    if (turn == 21 || turn == 22) {
        return turn + 7;
    }
    if (turn == 25 || turn == 26) {
        return turn + 12;
    }
    if (turn == 27 || turn == 28) {
        return turn + 5;
    }
    return turn == 39 ? 10 : 0;
}
} // namespace
} // namespace process
} // namespace nbt
#endif
