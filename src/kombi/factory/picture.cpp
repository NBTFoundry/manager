// SPDX-License-Identifier: MPL-2.0
#include "nbt/kombi/bytes.hpp"
#include "nbt/kombi/native.hpp"
#include <string.h>

namespace nbt {
namespace kombi {
bool compose(uint8_t target, uint16_t counter, const uint8_t *pixels, size_t size, uint8_t *screen,
             size_t stride, size_t capacity) {
    const size_t row = 800 * 4;
    unsigned width, height;
    if (!screen || stride < row || stride > 16384 || capacity / stride < 480 ||
        target < NBT_HUD_277_160 || target > NBT_HUD_460_237 ||
        !dimensions(target, width, height)) {
        return false;
    }
    const size_t native = width * height * 4;
    if (pixels ? (size != native && size != NBT_HUD_CANVAS_BYTES) : size != 0) {
        return false;
    }
    // Row zero is the producer's metadata strip. The counter, plane and
    // context fields here are in producer byte order, not the CSI decoder's.
    const bool cluster = target != NBT_HUD_277_160;
    memset(screen, 0, row);
    put16(screen, counter);
    screen[4] = cluster;
    screen[5] = !cluster;
    put16(screen + 6, 1);
    put32(screen + 16, cluster ? 4002 : 4001);

    const Image canvas = {pixels, 620, 313};
    for (unsigned y = 0; y < 479; ++y) {
        uint8_t *line = screen + (y + 1) * stride;
        if (!pixels || y >= height) {
            memset(line, 0, row);
            continue;
        }
        const unsigned span = width * 4;
        if (size == native) {
            memcpy(line, pixels + y * span, span);
        } else {
            for (unsigned x = 0; x < width; ++x) {
                memcpy(line + x * 4, canvas.pixel(x, y, width, height), 4);
            }
        }
        memset(line + span, 0, row - span);
    }
    return true;
}
} // namespace kombi
} // namespace nbt
