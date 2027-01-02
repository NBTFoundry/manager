// SPDX-License-Identifier: MPL-2.0
#include "nbt/process/terminal.hpp"
#include "nbt/process/display.hpp"
#include <stdio.h>
#include <stdlib.h>
namespace nbt {
namespace process {
Command &Transaction::add(unsigned method, unsigned handle, unsigned size) {
    Command &c = commands[count++];
    c.method = method;
    c.size = size;
    memset(c.bytes, 0, size);
    c.bytes[1] = static_cast<uint8_t>(handle);
    return c;
}
void Transaction::visible(unsigned handle, bool on) {
    add(0x204, handle, 3).bytes[2] = on;
}
namespace {
void text(Transaction &t, unsigned handle, const char *s) {
    Command &c = t.add(0x210, handle, 69);
    unsigned n = 0;
    for (; *s && n < 32; s++) {
        unsigned char ch = static_cast<uint8_t>(*s);
        if ((ch & 192) == 128) {
            continue;
        }
        c.bytes[4 + 2 * n++] = ((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'z') ||
                                (ch >= 'A' && ch <= 'Z') || strchr("./-", ch))
                                   ? ch
                                   : ' ';
    }
    c.size = 5 + 2 * n;
}
void shape(Transaction &t, unsigned buffer, unsigned item, const uint8_t *d, unsigned width,
           unsigned height) {
    const bool box = d[5] != 0;
    const unsigned roles[] = {7, 4, 3, 4};
    t.add(box ? 0x21b : 0x218, buffer, 3).bytes[2] = static_cast<uint8_t>(roles[d[4]]);
    t.add(box ? 0x21c : 0x219, buffer, 3).bytes[2] = 1;
    Command &c = t.add(0x21d, buffer, box ? 22 : 14);
    c.bytes[3] = static_cast<uint8_t>(item);
    c.bytes[4] = box ? 3 : 2;
    c.bytes[5] = box ? 4 : 2;
    for (unsigned i = 0; i < c.bytes[5]; i++) {
        const unsigned x = box ? (i == 1 || i == 2) : i, y = box ? (i >= 2) : i;
        c.bytes[7 + 4 * i] = static_cast<uint8_t>(d[2 * x] * width / 160);
        c.bytes[9 + 4 * i] = static_cast<uint8_t>(d[2 * y + 1] * height / 96);
    }
}
void raster(const nbt_hud_frame &frame, uint8_t *pixels) {
    memset(pixels, 0, NBT_HUD_BYTES);
    const uint8_t *p = reinterpret_cast<const uint8_t *>(frame.label);
    for (unsigned i = 0; i < frame.detail; i++, p += 6) {
        int dx = int(p[2]) - p[0], dy = int(p[3]) - p[1];
        const int steps = abs(dx) > abs(dy) ? abs(dx) : abs(dy);
        for (int j = 0; j <= (p[5] ? abs(dy) : steps); j++) {
            for (int k = 0; k <= (p[5] ? abs(dx) : 0); k++) {
                int x = p[0] + (p[5] ? (dx < 0 ? -k : k) : j * dx / (steps ? steps : 1));
                int y = p[1] + (p[5] ? (dy < 0 ? -j : j) : j * dy / (steps ? steps : 1));
                unsigned shift = 6u - 2u * (unsigned(x) % 4);
                uint8_t &v = pixels[y * 40 + x / 4];
                v = static_cast<uint8_t>((v & ~(3u << shift)) | (p[4] << shift));
            }
        }
    }
}
struct Glyph {
    char symbol;
    uint8_t rows[7]; // five columns, the leftmost in bit 4
};
const Glyph glyphs[] = {{'0', {14, 17, 17, 17, 17, 17, 14}}, {'1', {4, 12, 4, 4, 4, 4, 14}},
                        {'2', {14, 17, 1, 6, 8, 16, 31}},    {'3', {14, 17, 1, 6, 1, 17, 14}},
                        {'4', {2, 6, 10, 18, 31, 2, 2}},     {'5', {31, 16, 30, 1, 1, 17, 14}},
                        {'6', {14, 16, 16, 30, 17, 17, 14}}, {'7', {31, 1, 2, 4, 4, 4, 4}},
                        {'8', {14, 17, 17, 14, 17, 17, 14}}, {'9', {14, 17, 17, 15, 1, 1, 14}},
                        {'D', {30, 17, 17, 17, 17, 17, 30}}, {'M', {17, 27, 21, 21, 17, 17, 17}},
                        {'N', {17, 25, 21, 19, 17, 17, 17}}, {'P', {30, 17, 17, 30, 16, 16, 16}},
                        {'R', {30, 17, 17, 30, 20, 18, 17}}};
// A line of glyphs, each dot `scale` pixels wide and high.
void letters(uint8_t *pixels, const char *s, unsigned x, unsigned y, unsigned scale,
             unsigned color) {
    for (; *s; s++, x += 6 * scale) {
        for (const Glyph &glyph : glyphs) {
            if (glyph.symbol != *s) {
                continue;
            }
            for (unsigned i = 0; i < 35 * scale * scale; i++) {
                const unsigned dx = i % (5 * scale), dy = i / (5 * scale);
                const unsigned px = x + dx, py = y + dy;
                if (px < NBT_HUD_WIDTH && py < NBT_HUD_HEIGHT &&
                    (glyph.rows[dy / scale] & (16u >> (dx / scale)))) {
                    uint8_t &v = pixels[py * 40 + px / 4];
                    v = static_cast<uint8_t>(v | (color << (6u - 2u * (px % 4))));
                }
            }
        }
    }
}
// RPM over the gear. A missing value leaves the other one in the middle. Each row with dots in it
// costs the terminal 70 ms for every 200 bytes, so the picture is low and has no unit: at twice
// the size it followed the engine 2.5 s late on an F36 (manager #32).
void instruments(const nbt_hud_frame &frame, uint8_t *pixels) {
    memset(pixels, 0, NBT_HUD_BYTES);
    char line[100];
    displayText(frame, line);
    const bool rpm = nbt_hud_number(frame) != UINT32_MAX;
    char *gear = line;
    if (rpm) {
        gear = strchr(line, ' ');
        *gear = 0;
        gear += gear[4] ? 5 : 4; // past "RPM" and its space
        const unsigned width = unsigned(strlen(line)) * 12;
        letters(pixels, line, (NBT_HUD_WIDTH + 2 - width) / 2, frame.detail ? 25 : 41, 2, 2);
    }
    const unsigned width = unsigned(strlen(gear)) * 24;
    if (width) {
        letters(pixels, gear, (NBT_HUD_WIDTH + 4 - width) / 2, rpm ? 43 : 34, 4, 1);
    }
}
} // namespace
void Transaction::vector(const nbt_hud_frame &f, bool f15, bool compact) {
    const unsigned buffer = f15 ? 5 : 6;
    if (f.kind == NBT_HUD_CLEAR) {
        visible(1, false);
        add(0x220, buffer, 2);
        return;
    }
    char line[100], distance[12] = {};
    displayText(f, line);
    visible(1, true);
    if (f.kind == NBT_HUD_TURN) {
        snprintf(distance, sizeof(distance), "%u", unsigned(nbt_hud_number(f)));
    }
    text(*this, f15 ? 12 : 2, line);
    text(*this, f15 ? 16 : 3, distance);
    text(*this, f15 ? 13 : 4, distance[0] ? "m" : "");
    visible(f15 ? 12 : 2, line[0]);
    add(0x220, buffer, 2);
    const unsigned w = compact ? 126 : f15 ? 136 : 176, h = compact ? 77 : f15 ? 110 : 126;
    if (f.kind == NBT_HUD_DRAW) {
        for (unsigned i = 0; i < f.detail; i++) {
            shape(*this, buffer, i, reinterpret_cast<const uint8_t *>(f.label) + 6 * i, w, h);
        }
    } else if (f.kind == NBT_HUD_TURN && f.detail == 39) {
        const uint8_t flag[] = {80, 16, 115, 40, 1, 1};
        const uint8_t pole[] = {80, 16, 80, 74, 1, 0};
        shape(*this, buffer, 0, flag, w, h);
        shape(*this, buffer, 1, pole, w, h);
    } else if (f.kind == NBT_HUD_TURN && (f.detail <= 12 || f.detail == 21 || f.detail == 22 ||
                                          (f.detail >= 25 && f.detail <= 28))) {
        const bool straight = f.detail <= 2;
        const uint8_t x = straight ? 80 : (f.detail % 2 ? 25 : 135);
        const uint8_t back = straight ? 80 : (x < 80 ? 45 : 115);
        uint8_t arrow[][6] = {{80, 85, 80, 40, 1, 0},
                              {80, 40, x, 40, 1, 0},
                              {x, 40, back, 25, 1, 0},
                              {x, 40, back, 55, 1, 0}};
        if (straight) {
            arrow[0][3] = 20;
            arrow[2][1] = arrow[3][1] = 20;
            arrow[2][2] = 60;
            arrow[3][2] = 100;
            arrow[2][3] = arrow[3][3] = 38;
        }
        for (unsigned i = 0; i < 4; i++) {
            if (i != 1 || !straight) {
                shape(*this, buffer, i, arrow[i], w, h);
            }
        }
    }
    visible(buffer, true);
}
// Runs never cross scanlines. Retry noisy images with reduced horizontal detail.
void Transaction::bitmap(const nbt_hud_packet &p, bool nbt, unsigned shown) {
    const unsigned width = nbt ? 184 : 250, height = nbt ? 89 : 116, frame = nbt ? 38 : 16;
    const unsigned first = nbt ? 44 : 19, buffer = first + (shown == first);
    if (p.frame.kind == NBT_HUD_CLEAR) {
        if (shown) {
            visible(shown, false);
        }
        visible(frame, false);
        return;
    }
    uint8_t pixels[NBT_HUD_BYTES];
    if (p.frame.kind == NBT_HUD_DRAW) {
        raster(p.frame, pixels);
    } else if (p.frame.kind == NBT_HUD_DRIVE) {
        instruments(p.frame, pixels);
    } else {
        memcpy(pixels, p.pixels, sizeof(pixels));
    }
    const unsigned fit = height * 160 / 96, left = (width - fit) / 2;
    const unsigned colors[] = {0xff000000, 0xffffffff, 0xffffee00, 0xff00baff};
    unsigned used = 0;
    for (unsigned stride = 1; stride <= 4; stride *= 2) {
        count = used = 0;
        auto put = [&](unsigned byte) {
            if (used >= 51000) {
                return;
            }
            if (used % 200 == 0) {
                Command &c = add(0xc05, buffer, 10);
                c.bytes[6] = 129;
                c.bytes[7] = static_cast<uint8_t>(count);
            }
            Command &c = commands[count - 1];
            c.bytes[c.size++] = static_cast<uint8_t>(byte);
            used++;
        };
        put(0);
        put(width);
        put(0);
        put(height);
        for (unsigned y = 0; y < height; y++) {
            unsigned run = 0, last = 0;
            for (unsigned x = 0; x <= width; x++) {
                unsigned color = 0;
                if (x >= left && x < left + fit) {
                    const unsigned col = (x - left) / stride * stride * 160 / fit;
                    color = (pixels[(y * 96 / height) * 40 + col / 4] >> (6 - 2 * (col % 4))) & 3;
                }
                if (run && (color != last || run == 127 || x == width)) {
                    put(128 + run);
                    for (int bit = 24; bit >= 0; bit -= 8) {
                        put(colors[last] >> bit);
                    }
                    run = 0;
                }
                last = color;
                run++;
            }
        }
        if (used < 50993) {
            while ((used - 4) % 8) {
                put(0);
            }
            break;
        }
    }
    for (unsigned i = 0; i < count; i++) {
        commands[i].bytes[8] = static_cast<uint8_t>(count);
    }
    visible(buffer, true);
    if (shown) {
        visible(shown, false);
    }
    visible(frame, true);
    Command &step = add(0xc07, 0, 5);
    step.bytes[3] = static_cast<uint8_t>(frame);
    step.bytes[4] = 1;
}
} // namespace process
} // namespace nbt
