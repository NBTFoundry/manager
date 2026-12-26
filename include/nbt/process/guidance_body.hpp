// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <stdint.h>
#include <string.h>
namespace nbt {
namespace process {
// One next maneuver. Construct its resources and references from scratch.
// Object IDs are the model type in the high byte and index zero.
struct GuidanceBody {
    uint8_t bytes[320];
    unsigned size;
    explicit GuidanceBody(unsigned handle = 200) : bytes(), size(0) {
        if (handle) {
            word(handle);
        }
    }
    void byte(unsigned v) {
        if (size < sizeof(bytes)) {
            bytes[size++] = uint8_t(v);
        } else {
            ok = false;
        }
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
        variant = true;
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
        if (ok) {
            bytes[n + 3] = uint8_t(size - n - 4);
        }
    }
    void scalar(double value) {
        static_assert(sizeof(double) == 8, "SOME/IP binary64");
        uint64_t bits = 0;
        memcpy(&bits, &value, sizeof(bits));
        word(unsigned(bits >> 32));
        word(unsigned(bits));
    }
    void state(unsigned status) {
        model(33, 2);
        word(status == 2 || status == 7 ? 15u << 24 : UINT32_MAX);
        word(UINT32_MAX);
        byte(status);
        word(0);
        word(1u << 31);
        word(0);
        word(0);
        word(0xffefffff);
        word(UINT32_MAX);
        word(UINT32_MAX);
    }
    // The destination iDrive announces before guidance and takes back after it.
    void destination() {
        model(17, 1);
        word(0);
        word(0);
        half(0xb3);
        string("0");
        half(0x1ff);
        byte(0);
        for (int i = 0; i < 5; i++) {
            word(0);
        }
        word(0x6e8c);
        word(0);
        half(1);
    }
    // A publish follows the empty list, before the final destination.
    enum { EndCount = 6 };
    unsigned end(unsigned index) {
        switch (index) {
        case 0:
        case 1:
        case 2:
            state(index == 0 ? 7 : index == 1 ? 5 : 0);
            return 9;
        case 3:
            maneuvers(false);
            return 12;
        case 4:
            return 4;
        case 5:
            destination();
            return 9;
        default:
            return 0;
        }
    }
    void maneuvers(bool visible) {
        model(32, 1);
        word(visible);
        half(visible);
        word(visible ? 4 : 0);
        if (visible) {
            word(15u << 24);
        }
        word(0);
        word(0);
        half(0);
    }
    void distance(double value, const char *metres) {
        model(29, 4);
        byte(255);
        scalar(value);
        word(5);
        half(0x2143);
        byte(100);
        byte(100);
        byte(100);
        string(metres);
        byte(3);
        word(0);
        word(0);
    }
    void maneuver(unsigned arrow, bool picture = false) {
        model(15, 1);
        half(0);
        word(UINT32_MAX);
        byte(1);
        word(UINT32_MAX);
        byte(arrow);
        word(picture ? UINT32_MAX : 39u << 24);
        word(picture ? 34u << 24 : UINT32_MAX);
        word(picture ? 7u << 24 : UINT32_MAX);
        word(29u << 24);
        word(0);
        word(0);
        word(0);
    }
    bool complete() {
        if (!ok || (variant && (size < 22 || size - 17 > 255))) {
            return false;
        }
        if (variant) {
            bytes[12] = uint8_t(size - 17);
        }
        return true;
    }

private:
    bool ok = true, variant = false;
};
} // namespace process
} // namespace nbt
