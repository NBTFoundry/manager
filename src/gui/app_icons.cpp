// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/app_icons.hpp"
#include "nbt/storage/presentation.hpp"
#include "nbt/util.h"
#define LODEPNG_NO_COMPILE_CPP
#include "src/libs/lodepng/lodepng.h"
#include <string.h>
namespace nbt {
namespace gui {
namespace {
const unsigned kCount = NBT_APP_LIST_MAX + 1;
struct Icon {
    char id[49], name[65];
    unsigned char hash[32];
    bool loaded, decoded;
    alignas(16) unsigned char small[48 * 48 * 4], large[96 * 96 * 4], preview[128 * 128 * 4];
    lv_image_dsc_t images[3];
};
Icon icons[kCount];
nbt_fs root;
bool ready;
unsigned used;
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
void decode(Icon &icon, const package::Presentation &p) {
    snprintf(icon.name, sizeof(icon.name), "%s", p.name[0] ? p.name : icon.id);
    icon.decoded = false;
    if (p.icon.size() < 33 || p.icon.size() > package::kIconMax) {
        return;
    }
    const uint8_t header[] = {137, 80, 78, 71, 13, 10, 26, 10, 0, 0, 0, 13, 73, 72, 68,
                              82,  0,  0,  1,  0,  0,  0,  1,  0, 8, 6, 0,  0,  0};
    if (memcmp(p.icon.data(), header, sizeof(header))) {
        return;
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
    const unsigned error = lodepng_decode(&rgba, &w, &h, &state, p.icon.data(), p.icon.size());
    lodepng_state_cleanup(&state);
    // LVGL's LodePNG fork returns an owned draw buffer, not a raw pixel allocation.
    lv_draw_buf_t *decoded = reinterpret_cast<lv_draw_buf_t *>(rgba);
    if (!error && w == 256 && h == 256 && decoded && decoded->data) {
        resize(decoded->data, icon.small, 48);
        resize(decoded->data, icon.large, 96);
        resize(decoded->data, icon.preview, 128);
        descriptor(icon.images[0], icon.small, 48);
        descriptor(icon.images[1], icon.large, 96);
        descriptor(icon.images[2], icon.preview, 128);
        icon.decoded = true;
    }
    if (decoded) {
        lv_draw_buf_destroy(decoded);
    }
}
void initializeDecoder() {
    // app names are requested while building the first view, before the renderer binds a display.
    lv_init();
}
} // namespace
void appIconsStart(const char *path) {
    used = 0;
    memset(icons, 0, sizeof(icons));
    ready = path && !nbt_fs_init(&root, path, NULL, 0);
    initializeDecoder();
}
unsigned char appIcon(const char *id) {
    if (!ready || !nbt_token_valid(id, 48, 0)) {
        return 0;
    }
    unsigned slot = 0;
    while (slot < used && strcmp(icons[slot].id, id)) {
        ++slot;
    }
    if (slot == used) {
        if (used == kCount - 1) {
            unsigned char hash[32];
            slot = 0;
            while (slot < used && storage::presentationDigest(&root, icons[slot].id, hash)) {
                ++slot;
            }
            if (slot == used) {
                return 0;
            }
            memset(&icons[slot], 0, sizeof(icons[slot]));
        } else {
            ++used;
        }
        snprintf(icons[slot].id, sizeof(icons[slot].id), "%s", id);
    }
    Icon &icon = icons[slot];
    unsigned char hash[32];
    if (!storage::presentationDigest(&root, id, hash)) {
        return 0;
    }
    if (!icon.loaded || memcmp(icon.hash, hash, 32)) {
        package::Presentation presentation;
        (void)storage::installedPresentation(&root, id, presentation);
        decode(icon, presentation);
        memcpy(icon.hash, hash, 32);
        icon.loaded = true;
    }
    return static_cast<unsigned char>(slot + 1);
}
unsigned char reviewIcon(const char *digest) {
    unsigned char hash[32];
    if (!ready || !digest || strlen(digest) != 64 || nbt_hex_decode(digest, hash, 32)) {
        return 0;
    }
    Icon &icon = icons[kCount - 1];
    if (!icon.loaded || memcmp(icon.hash, hash, 32)) {
        package::Presentation presentation;
        if (!storage::loadPresentation(&root, hash, presentation)) {
            return 0;
        }
        icon.id[0] = 0;
        decode(icon, presentation);
        memcpy(icon.hash, hash, 32);
        icon.loaded = true;
    }
    return static_cast<unsigned char>(kCount);
}
const char *appIconName(unsigned char index) {
    return index && index <= kCount ? icons[index - 1].name : "";
}
const char *appDisplayName(const char *id) {
    if (!id || !id[0]) {
        return "";
    }
    if (!strcmp(id, "manager")) {
        return "NBT Manager";
    }
    const char *name = appIconName(appIcon(id));
    return name && name[0] ? name : id;
}
const lv_image_dsc_t *appIconImage(unsigned char index, bool large) {
    return index && index <= kCount && icons[index - 1].decoded
               ? &icons[index - 1].images[large ? 1 : 0]
               : NULL;
}
const lv_image_dsc_t *appIconPreview(unsigned char index) {
    return index && index <= kCount && icons[index - 1].decoded ? &icons[index - 1].images[2]
                                                                : NULL;
}
} // namespace gui
} // namespace nbt
