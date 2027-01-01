// SPDX-License-Identifier: MPL-2.0
#include "app_icon_picture.hpp"

#include "nbt/package/presentation.hpp"
#define LODEPNG_NO_COMPILE_CPP
#include "src/libs/lodepng/lodepng.h"

#include <stdlib.h>
#include <string.h>

namespace nbt {
namespace gui {
namespace {

const unsigned kSides[3] = {48, 96, 128};
const size_t kAlign = 16, kPixels = (48 * 48 + 96 * 96 + 128 * 128) * 4; // each a multiple of 16

void descriptor(lv_image_dsc_t &image, unsigned char *pixels, unsigned side) {
    memset(&image, 0, sizeof(image));
    image.header.magic = LV_IMAGE_HEADER_MAGIC;
    image.header.cf = LV_COLOR_FORMAT_ARGB8888;
    image.header.w = image.header.h = static_cast<uint16_t>(side);
    image.header.stride = static_cast<uint16_t>(side * 4);
    image.data_size = side * side * 4;
    image.data = pixels;
}
void resize(const unsigned char *rgba, unsigned char *bgra, unsigned side) {
    // Area averaging in premultiplied space preserves transparent icon edges.
    for (unsigned y = 0; y < side; ++y) {
        for (unsigned x = 0; x < side; ++x) {
            unsigned sum[4] = {}, count = 0;
            const unsigned y0 = y * 256 / side, y1 = (y + 1) * 256 / side;
            const unsigned x0 = x * 256 / side, x1 = (x + 1) * 256 / side;
            for (unsigned sy = y0; sy < y1; ++sy) {
                for (unsigned sx = x0; sx < x1; ++sx) {
                    const unsigned char *p = rgba + (sy * 256 + sx) * 4;
                    for (unsigned c = 0; c < 3; ++c) {
                        sum[c] += p[c] * p[3];
                    }
                    sum[3] += p[3];
                    ++count;
                }
            }
            unsigned char *p = bgra + (y * side + x) * 4;
            for (unsigned c = 0; c < 3; ++c) {
                p[2 - c] = static_cast<unsigned char>(sum[3] ? sum[c] / sum[3] : 0u);
            }
            p[3] = static_cast<unsigned char>(sum[3] / count);
        }
    }
}

} // namespace

bool iconPicture(const std::vector<uint8_t> &png, unsigned char *&pixels,
                 lv_image_dsc_t (&images)[3]) {
    if (png.size() < 33 || png.size() > package::kIconMax) {
        return false;
    }
    const uint8_t header[] = {137, 80, 78, 71, 13, 10, 26, 10, 0, 0, 0, 13, 73, 72, 68,
                              82,  0,  0,  1,  0,  0,  0,  1,  0, 8, 6, 0,  0,  0};
    if (memcmp(png.data(), header, sizeof(header))) {
        return false;
    }
    LodePNGState state;
    lodepng_state_init(&state);
    state.decoder.zlibsettings.max_output_size = 256u * 1025u;
    state.decoder.max_text_size = 4096;
    state.decoder.max_icc_size = 4096;
    state.decoder.read_text_chunks = 0;
    state.decoder.remember_unknown_chunks = 0;
    unsigned char *rgba = NULL;
    unsigned w = 0, h = 0;
    const unsigned error = lodepng_decode(&rgba, &w, &h, &state, png.data(), png.size());
    lodepng_state_cleanup(&state);
    // LVGL's LodePNG fork returns an owned draw buffer, not a raw pixel allocation.
    lv_draw_buf_t *decoded = reinterpret_cast<lv_draw_buf_t *>(rgba);
    if (!pixels) { // never freed: a slot is used again
        pixels = static_cast<unsigned char *>(malloc(kPixels + kAlign));
    }
    const bool good = !error && w == 256 && h == 256 && decoded && decoded->data && pixels;
    if (good) {
        unsigned char *at =
            pixels + (kAlign - reinterpret_cast<uintptr_t>(pixels) % kAlign) % kAlign;
        for (unsigned i = 0; i < 3; ++i) {
            resize(decoded->data, at, kSides[i]);
            descriptor(images[i], at, kSides[i]);
            at += kSides[i] * kSides[i] * 4;
        }
    }
    if (decoded) {
        lv_draw_buf_destroy(decoded);
    }
    return good;
}

} // namespace gui
} // namespace nbt
