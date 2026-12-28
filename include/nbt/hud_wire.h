// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_HUD_WIRE_H
#define NBT_HUD_WIRE_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* One versioned datagram. Byte fields only, no ABI padding. Timestamp is
 * monotonic milliseconds, little endian. Unused bytes must be zero. */
enum {
    NBT_HUD_CLEAR = 0,
    NBT_HUD_TEXT = 1,
    NBT_HUD_DRIVE = 2,
    NBT_HUD_TURN = 3,
    NBT_HUD_YIELD = 4,
    NBT_HUD_FEATURES = 5,
    NBT_HUD_IMAGE = 6,
    NBT_HUD_DRAW = 7,
    NBT_HUD_VIDEO = 8,
    NBT_HUD_VIDEO_QUERY = 9
};
enum {
    NBT_HUD_LINES = 1,
    NBT_HUD_INSTRUMENTS = 2,
    NBT_HUD_GUIDANCE = 4,
    NBT_HUD_MAP = 8,
    NBT_HUD_GRAPHICS = 16,
    NBT_HUD_STREAM = 32
};

// Video is a sequence of map-sized datagrams on the same socket. Zero
// means a 620 x 313 canvas which the display fits to its actual destination.
enum {
    NBT_HUD_CANVAS = 0,
    NBT_HUD_277_160 = 1,
    NBT_HUD_620_313 = 2,
    NBT_HUD_460_237 = 3,
    NBT_HUD_250_116 = 4,
    NBT_HUD_184_89 = 5,
    NBT_HUD_CANVAS_BYTES = 620 * 313 * 4,
    NBT_HUD_WIDTH = 160,
    NBT_HUD_HEIGHT = 96,
    NBT_HUD_BYTES = NBT_HUD_WIDTH * NBT_HUD_HEIGHT / 4
};
static inline size_t nbt_hud_video_bytes(unsigned format) {
    const unsigned sizes[] = {NBT_HUD_CANVAS_BYTES, 277 * 160 * 4, NBT_HUD_CANVAS_BYTES,
                              460 * 237 * 4,        250 * 116 * 4, 184 * 89 * 4};
    return format <= NBT_HUD_184_89 ? sizes[format] : 0;
}
typedef struct {
    uint8_t version, kind, detail, reserved, time[8], number[4];
    char label[97];
} nbt_hud_frame;

static inline uint64_t nbt_hud_time(const nbt_hud_frame &f) {
    uint64_t value = 0;
    for (unsigned i = 8; i; --i) {
        value = (value << 8) | f.time[i - 1];
    }
    return value;
}
static inline uint32_t nbt_hud_number(const nbt_hud_frame &f) {
    uint32_t value = 0;
    for (unsigned i = 4; i; --i) {
        value = (value << 8) | f.number[i - 1];
    }
    return value;
}
static inline nbt_hud_frame nbt_hud_make(uint8_t kind, uint64_t now, uint32_t number = 0,
                                         uint8_t detail = 0) {
    nbt_hud_frame f = nbt_hud_frame();
    f.version = 1;
    f.kind = kind;
    f.detail = detail;
    for (unsigned i = 0; i < 8; i++) {
        f.time[i] = static_cast<uint8_t>(now >> (8 * i));
    }
    for (unsigned i = 0; i < 4; i++) {
        f.number[i] = static_cast<uint8_t>(number >> (8 * i));
    }
    return f;
}
// Printable UTF-8 only. Reject surrogates, overlong forms and bidi overrides.
static inline bool nbt_hud_label(const char *s, size_t size) {
    const unsigned char *p = reinterpret_cast<const unsigned char *>(s);
    for (size_t i = 0; i < size;) {
        const unsigned c = p[i++];
        if (c < 32 || (c >= 127 && c < 194) || c > 244) {
            return false;
        }
        if (c < 127) {
            continue;
        }
        const unsigned n = c < 224 ? 1 : c < 240 ? 2 : 3;
        if (size - i < n) {
            return false;
        }
        unsigned cp = c & (63u >> n);
        for (unsigned j = 0; j < n; j++) {
            if ((p[i] & 192) != 128) {
                return false;
            }
            cp = (cp << 6) | (p[i++] & 63);
        }
        if (cp < 160 || (n == 2 && cp < 2048) || (n == 3 && cp < 65536) ||
            (cp >= 0xd800 && cp <= 0xdfff) || cp > 0x10ffff || (cp >= 0x2028 && cp <= 0x202e) ||
            (cp >= 0x2066 && cp <= 0x2069)) {
            return false;
        }
    }
    return true;
}
static inline bool nbt_hud_valid(const nbt_hud_frame &f, uint64_t now) {
    const uint64_t at = nbt_hud_time(f);
    if (f.version != 1 || f.reserved || now < at || now - at > 1200) {
        return false;
    }
    if (f.kind == NBT_HUD_DRAW) {
        if (!f.detail || f.detail > 16 || nbt_hud_number(f)) {
            return false;
        }
        const uint8_t *data = reinterpret_cast<const uint8_t *>(f.label);
        for (unsigned i = 0; i < sizeof(f.label); ++i) {
            if (i >= 6u * f.detail) {
                if (data[i]) {
                    return false;
                }
            } else {
                const unsigned limits[] = {160, 96, 160, 96, 4, 2};
                if (data[i] >= limits[i % 6]) {
                    return false;
                }
            }
        }
        return true;
    }
    const char *end = static_cast<const char *>(memchr(f.label, 0, sizeof(f.label)));
    if (!end || !nbt_hud_label(f.label, static_cast<size_t>(end - f.label))) {
        return false;
    }
    for (; end < f.label + sizeof(f.label); end++) {
        if (*end) {
            return false;
        }
    }
    const uint32_t v = nbt_hud_number(f);
    switch (f.kind) {
    case NBT_HUD_VIDEO:
        return !f.label[0] && v < nbt_hud_video_bytes(f.detail) && !(v % NBT_HUD_BYTES);
    case NBT_HUD_VIDEO_QUERY:
    case NBT_HUD_IMAGE:
    case NBT_HUD_CLEAR:
    case NBT_HUD_YIELD:
        return !f.label[0] && !v && !f.detail;
    case NBT_HUD_TEXT:
        return f.label[0] && !v && !f.detail;
    // 0 unknown, 1 park, 2 reverse, 3 neutral, 4..15 forward gears.
    case NBT_HUD_DRIVE:
        return !f.label[0] && f.detail <= 15 && (v <= 20000 || (v == UINT32_MAX && f.detail));
    case NBT_HUD_TURN:
        return f.detail >= 1 && f.detail <= 46 && v <= 999999;
    case NBT_HUD_FEATURES:
        return !f.label[0] && !(f.detail & ~63u) &&
               (!v || ((f.detail & NBT_HUD_STREAM) && nbt_hud_video_bytes(v)));
    default:
        return false;
    }
}

// The map extension is one datagram, never a partial frame or a path.
// 160x96, four pixels per byte, leftmost pixel in the high bits.
struct nbt_hud_packet {
    nbt_hud_frame frame;
    uint8_t pixels[NBT_HUD_BYTES];
};
static inline size_t nbt_hud_size(const nbt_hud_frame &f) {
    if (f.kind == NBT_HUD_VIDEO) {
        const size_t total = nbt_hud_video_bytes(f.detail), offset = nbt_hud_number(f);
        const size_t left = offset < total ? total - offset : 0;
        return sizeof(f) + (left < NBT_HUD_BYTES ? left : size_t(NBT_HUD_BYTES));
    }
    return f.kind == NBT_HUD_IMAGE ? sizeof(nbt_hud_packet) : sizeof(f);
}
static inline bool nbt_hud_decode(const void *data, size_t size, uint64_t now,
                                  nbt_hud_packet &packet) {
    if (!data || size < sizeof(nbt_hud_frame)) {
        return false;
    }
    nbt_hud_frame f;
    memcpy(&f, data, sizeof(f));
    if (size != nbt_hud_size(f) || !nbt_hud_valid(f, now)) {
        return false;
    }
    memcpy(&packet, data, size);
    return true;
}
#endif
