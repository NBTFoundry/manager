// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/volume_pill.hpp"

#include "nbt/ui/draw.hpp"
#include "nbt/ui/fonts.hpp"
#include "nbt/ui/text.hpp"
#include "nbt/ui/theme.hpp"

#include <new>
#include <stdio.h>
#include <string.h>

extern "C" const nbt_ui_font_set nbt_font; // src/gui/fonts (tools/make_fonts.py)

namespace nbt {
namespace gui {
namespace {

using ui::draw::box;
using ui::draw::px;

// At density 1: the pill, the dark frame around it, the accent's strip.
const int32_t kWidth = 236, kHeight = 34, kEdge = 2, kStrip = 3, kPad = 10, kIcon = 18,
              kFigure = 34;
// A speaker's outline and its two waves. LVGL keeps a line's points: one array per density.
const lv_point_precise_t kSpeaker[] = {{1, 6}, {4, 6}, {8, 2}, {8, 14}, {4, 10}, {1, 10}, {1, 6}};
const lv_point_precise_t kSpeaker2[] = {{2, 12}, {8, 12}, {16, 4}, {16, 28},
                                        {8, 20}, {2, 20}, {2, 12}};
const lv_point_precise_t kMuteA[] = {{11, 5}, {16, 11}};
const lv_point_precise_t kMuteB[] = {{16, 5}, {11, 11}};
const lv_point_precise_t kMuteA2[] = {{22, 10}, {32, 22}};
const lv_point_precise_t kMuteB2[] = {{32, 10}, {22, 22}};

bool wave(lv_obj_t *parent, int32_t cx, int32_t cy, int32_t r, uint32_t color) {
    lv_obj_t *arc = lv_arc_create(parent);
    if (!arc) {
        return false;
    }
    lv_obj_remove_style_all(arc);
    lv_obj_set_pos(arc, cx - r, cy - r);
    lv_obj_set_size(arc, 2 * r, 2 * r);
    lv_arc_set_bg_angles(arc, 315, 45);
    lv_arc_set_angles(arc, 315, 45);
    const lv_part_t parts[] = {LV_PART_MAIN, LV_PART_INDICATOR};
    for (size_t i = 0; i < 2; ++i) {
        lv_obj_set_style_arc_width(arc, px(2), parts[i]);
        lv_obj_set_style_arc_color(arc, lv_color_hex(color), parts[i]);
        lv_obj_set_style_arc_opa(arc, LV_OPA_COVER, parts[i]);
        lv_obj_set_style_arc_rounded(arc, true, parts[i]);
    }
    return true;
}

/* The speaker, kIcon wide, its middle at height `cy`: the waves grow with the
 * volume, none when it is off. */
bool speaker(lv_obj_t *parent, int32_t x, int32_t cy, uint32_t color, uint32_t muteColor, int pct) {
    lv_obj_t *shape = lv_line_create(parent);
    if (!shape) {
        return false;
    }
    const bool hi = ui::draw::density() >= 2;
    lv_line_set_points(shape, hi ? kSpeaker2 : kSpeaker, sizeof(kSpeaker) / sizeof(kSpeaker[0]));
    lv_obj_set_pos(shape, x, cy - px(8));
    lv_obj_set_style_line_width(shape, px(2), 0);
    lv_obj_set_style_line_color(shape, lv_color_hex(color), 0);
    lv_obj_set_style_line_rounded(shape, true, 0);
    if (pct <= 0) {
        const lv_point_precise_t *const lines[2] = {hi ? kMuteA2 : kMuteA, hi ? kMuteB2 : kMuteB};
        for (size_t i = 0; i < 2; ++i) {
            lv_obj_t *slash = lv_line_create(parent);
            if (!slash) {
                return false;
            }
            lv_line_set_points(slash, lines[i], 2);
            lv_obj_set_pos(slash, x, cy - px(8));
            lv_obj_set_style_line_width(slash, px(2), 0);
            lv_obj_set_style_line_color(slash, lv_color_hex(muteColor), 0);
            lv_obj_set_style_line_rounded(slash, true, 0);
        }
        return true;
    }
    return wave(parent, x + px(9), cy, px(5), color) &&
           (pct < 50 || wave(parent, x + px(9), cy, px(9), color));
}

bool build(lv_obj_t *screen, const ui::Palette &c, const ui::Fonts &fonts, int pct) {
    const int32_t edge = px(kEdge), w = px(kWidth), h = px(kHeight), strip = px(kStrip);
    const int32_t pad = px(kPad), inner = h - 2 * px(1);
    lv_obj_set_style_bg_opa(screen, LV_OPA_TRANSP, 0);
    lv_obj_set_scrollable(screen, false);
    lv_obj_t *holder = box(screen, 0, 0, w + 2 * edge, h + 2 * edge, 0, LV_OPA_TRANSP, 0);
    if (!holder) {
        return false;
    }
    lv_obj_set_style_border_color(holder, lv_color_black(), 0);
    lv_obj_set_style_border_width(holder, edge, 0);
    lv_obj_set_style_border_opa(holder, LV_OPA_50, 0);
    lv_obj_set_scrollable(holder, false);
    lv_obj_t *panel = box(holder, 0, 0, w, h, c.dialog, LV_OPA_90, ui::draw::corner(c, h));
    if (!panel) {
        return false;
    }
    lv_obj_set_style_border_color(panel, lv_color_hex(c.rule), 0);
    lv_obj_set_style_border_width(panel, px(1), 0);
    lv_obj_set_style_clip_corner(panel, true, 0);
    lv_obj_set_scrollable(panel, false);
    char figure[8];
    snprintf(figure, sizeof(figure), "%d", pct);
    const int32_t line = lv_font_get_line_height(fonts.item);
    const int32_t barX = strip + pad + px(kIcon) + pad;
    const int32_t figureX = w - 2 * px(1) - pad - px(kFigure);
    lv_obj_t *number = ui::draw::label(panel, figure, fonts.item, c.foreground, figureX,
                                       (inner - line) / 2, px(kFigure));
    if (!number || !box(panel, 0, 0, strip, inner, c.accent, LV_OPA_COVER, 0) ||
        !speaker(panel, strip + pad, inner / 2, pct <= 0 ? c.muted : c.foreground, c.accent, pct) ||
        ui::draw::bar_to(c, panel, barX, (inner - px(ui::draw::kBarHeight)) / 2,
                         figureX - pad - barX, pct * 10)) {
        return false;
    }
    lv_obj_set_style_text_align(number, LV_TEXT_ALIGN_RIGHT, 0);
    return true;
}

} // namespace

VolumePill::VolumePill() : pixels_(), surface_(), width_(0), height_(0) {
}

VolumePill::~VolumePill() {
    release();
}

void VolumePill::release() {
    surface_.release();
    pixels_.reset();
    width_ = height_ = 0;
}

bool VolumePill::draw(int pct, int theme, int density) {
    pct = pct < 0 ? 0 : pct > 100 ? 100 : pct;
    ui::draw::set_density(density);
    const size_t width = static_cast<size_t>(px(kWidth + 2 * kEdge));
    const size_t height = static_cast<size_t>(px(kHeight + 2 * kEdge));
    if (!pixels_ || width != width_ || height != height_) {
        release();
        pixels_.reset(new (std::nothrow) unsigned char[width * height * 4]);
        if (!pixels_) {
            return false;
        }
        width_ = width;
        height_ = height;
    }
    memset(pixels_.get(), 0, width_ * height_ * 4);
    ui::Frame frame = {pixels_.get(), width_, height_, width_ * 4};
    if (!surface_.bind(frame, true, NULL)) {
        return false;
    }
    ui::use_fonts(&nbt_font);
    lv_obj_t *screen = surface_.screen();
    lv_obj_clean(screen);
    const ui::Palette colors = ui::draw::scaled(ui::palette(static_cast<ui::Theme>(theme)));
    if (!build(screen, colors, ui::fonts(ui::language(), ui::draw::density()), pct)) {
        return false;
    }
    lv_obj_invalidate(screen);
    surface_.refresh(NULL);
    return true;
}

bool VolumePill::put(Frame &frame, size_t x, size_t y, unsigned shown) const {
    if (!pixels_ || !frame.valid() || x > frame.width || y > frame.height ||
        width_ > frame.width - x || height_ > frame.height - y) {
        return false;
    }
    const unsigned scale = shown > 256 ? 256 : shown;
    for (size_t row = 0; row < height_; ++row) {
        const unsigned char *from = pixels_.get() + row * width_ * 4;
        unsigned char *to = frame.pixels + (y + row) * frame.stride + x * 4;
        for (size_t i = 0; i < width_ * 4; i += 4) {
            const unsigned alpha = from[i + 3] * scale / 256;
            to[i] = static_cast<unsigned char>(from[i] * alpha / 255);
            to[i + 1] = static_cast<unsigned char>(from[i + 1] * alpha / 255);
            to[i + 2] = static_cast<unsigned char>(from[i + 2] * alpha / 255);
            to[i + 3] = static_cast<unsigned char>(alpha);
        }
    }
    return true;
}

#if NBT_WAL_DISPLAY
bool VolumePill::blend(Frame &frame, size_t x, size_t y, unsigned shown) const {
    if (!pixels_ || !frame.valid() || x > frame.width || y > frame.height ||
        width_ > frame.width - x || height_ > frame.height - y) {
        return false;
    }
    const unsigned scale = shown > 256 ? 256 : shown;
    for (size_t row = 0; row < height_; ++row) {
        const unsigned char *from = pixels_.get() + row * width_ * 4;
        unsigned char *to = frame.pixels + (y + row) * frame.stride + x * 4;
        for (size_t i = 0; i < width_ * 4; i += 4) {
            const unsigned alpha = from[i + 3] * scale / 256;
            for (size_t c = 0; c < 3; ++c) {
                to[i + c] = static_cast<unsigned char>(
                    (from[i + c] * alpha + to[i + c] * (255u - alpha) + 127u) / 255u);
            }
        }
    }
    return true;
}
#endif

} // namespace gui
} // namespace nbt
