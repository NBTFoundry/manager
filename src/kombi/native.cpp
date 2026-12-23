// SPDX-License-Identifier: MPL-2.0
#include "nbt/kombi/native.hpp"
#include <time.h>
namespace nbt {
namespace kombi {
uint64_t timeMs() {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t)) {
        return 0;
    }
    return static_cast<uint64_t>(t.tv_sec) * 1000u + static_cast<uint64_t>(t.tv_nsec) / 1000000u;
}

bool dimensions(uint8_t target, unsigned &w, unsigned &h) {
    switch (target) {
    case NBT_HUD_277_160:
        w = 277;
        h = 160;
        return true;
    case NBT_HUD_620_313:
        w = 620;
        h = 313;
        return true;
    case NBT_HUD_460_237:
        w = 460;
        h = 237;
        return true;
    case NBT_HUD_250_116:
        w = 250;
        h = 116;
        return true;
    default:
        return false;
    }
}
const uint8_t *Image::pixel(unsigned x, unsigned y, unsigned w, unsigned h) const {
    const unsigned cw = width * h > height * w ? height * w / h : width;
    const unsigned ch = height * w > width * h ? width * h / w : height;
    const unsigned sx = (width - cw) / 2 + (2 * x + 1) * cw / (2 * w);
    const unsigned sy = (height - ch) / 2 + (2 * y + 1) * ch / (2 * h);
    return pixels + 4 * (sy * width + sx);
}
} // namespace kombi
} // namespace nbt
