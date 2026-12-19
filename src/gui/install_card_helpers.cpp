// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/install_card_helpers.hpp"
#include "nbt/gui/install_view.hpp"
#include "nbt/gui/text.hpp"
#include "nbt/install_progress.h"

namespace nbt {
namespace gui {
namespace draw {
namespace {

using ui::draw::box;
using ui::draw::label;
using ui::draw::px;

const lv_point_precise_t kCheck1[] = {{5, 11}, {9, 15}, {16, 7}};
const lv_point_precise_t kCheck2[] = {{10, 22}, {18, 30}, {32, 14}};
const lv_point_precise_t kCrossA1[] = {{6, 6}, {16, 16}};
const lv_point_precise_t kCrossB1[] = {{16, 6}, {6, 16}};
const lv_point_precise_t kCrossA2[] = {{12, 12}, {32, 32}};
const lv_point_precise_t kCrossB2[] = {{32, 12}, {12, 32}};
const lv_point_precise_t kOpen1[] = {{8, 6}, {15, 11}, {8, 16}};
const lv_point_precise_t kOpen2[] = {{16, 12}, {30, 22}, {16, 32}};

lv_obj_t *stroke(lv_obj_t *parent, const lv_point_precise_t *pts, uint32_t count, int32_t x,
                 int32_t y, uint32_t color) {
    lv_obj_t *line = lv_line_create(parent);
    if (!line) {
        return NULL;
    }
    lv_line_set_points(line, pts, count);
    lv_obj_set_pos(line, x, y);
    lv_obj_set_style_line_width(line, px(2), 0);
    lv_obj_set_style_line_color(line, lv_color_hex(color), 0);
    lv_obj_set_style_line_rounded(line, true, 0);
    return line;
}

} // namespace

uint32_t installCardKey(const UiView &v) {
    uint32_t h = 2166136261u;
    const auto mix = [&h](const void *data, size_t size) {
        const unsigned char *p = static_cast<const unsigned char *>(data);
        for (size_t i = 0; i < size; ++i) {
            h = (h ^ p[i]) * 16777619u;
        }
    };
    const int numbers[] = {static_cast<int>(v.screen),
                           static_cast<int>(v.focus),
                           v.progress,
                           v.stepProgress,
                           installArt(v) || v.screen == Result ? 0 : v.spinAngle,
                           v.installIcon,
                           static_cast<int>(v.installCount),
                           static_cast<int>(v.installIndex),
                           static_cast<int>(v.lineCount),
                           v.resultLaunch ? 1 : 0};
    mix(numbers, sizeof(numbers));
    mix(v.installSteps, sizeof(v.installSteps));
    mix(v.installName, sizeof(v.installName));
    mix(v.installVersion, sizeof(v.installVersion));
    mix(v.stepLabel, sizeof(v.stepLabel));
    mix(v.lines, sizeof(v.lines[0]) * (v.lineCount < kLines ? v.lineCount : kLines));
    mix(v.items, sizeof(v.items[0]) * 2);
    return h;
}

bool installCheck(lv_obj_t *parent, uint32_t color, int32_t x, int32_t y, int32_t side) {
    const int32_t ox = x + (side - px(22)) / 2, oy = y + (side - px(22)) / 2;
    return stroke(parent, ui::draw::density() >= 2 ? kCheck2 : kCheck1, 3, ox, oy, color) != NULL;
}

bool installSymbol(lv_obj_t *parent, uint32_t color, int32_t x, int32_t y, InstallSymbolKind kind) {
    const int32_t side = px(22);
    lv_obj_t *circle = box(parent, x, y, side, side, 0xffffff, LV_OPA_10, LV_RADIUS_CIRCLE);
    if (!circle) {
        return false;
    }
    lv_obj_set_style_border_width(circle, px(1), 0);
    lv_obj_set_style_border_color(circle, lv_color_hex(color), 0);
    lv_obj_set_style_border_opa(circle, LV_OPA_40, 0);
    if (kind == SymbolCheck) {
        return installCheck(parent, color, x, y, side);
    }
    const bool hi = ui::draw::density() >= 2;
    if (kind == SymbolOpen) {
        return stroke(parent, hi ? kOpen2 : kOpen1, 3, x, y, color) != NULL;
    }
    return stroke(parent, hi ? kCrossA2 : kCrossA1, 2, x, y, color) != NULL &&
           stroke(parent, hi ? kCrossB2 : kCrossB1, 2, x, y, color) != NULL;
}

bool installParcel(lv_obj_t *parent, const ui::Palette &c, int32_t x, int32_t y, int32_t art) {
    lv_obj_t *tile = box(parent, x, y, art, art, c.track, LV_OPA_COVER, px(6));
    if (!tile) {
        return false;
    }
    const int32_t w = art / 2, h = art * 2 / 5, bx = (art - w) / 2, by = (art - h) / 2;
    lv_obj_t *parcel = box(tile, bx, by, w, h, c.track, LV_OPA_TRANSP, px(2));
    if (!parcel || !box(tile, bx, by + h / 3, w, px(2), c.muted, LV_OPA_COVER, 0) ||
        !box(tile, (art - px(6)) / 2, by, px(6), h / 3, c.muted, LV_OPA_COVER, 0)) {
        return false;
    }
    lv_obj_set_style_border_width(parcel, px(2), 0);
    lv_obj_set_style_border_color(parcel, lv_color_hex(c.muted), 0);
    return true;
}

bool installTimeline(const ui::DrawContext &where, const UiView &v, int32_t left, int32_t right,
                     int32_t y, bool names) {
    const ui::Palette &c = where.colors;
    lv_obj_t *screen = where.screen;
    const int32_t node = px(22), barH = px(ui::draw::kBarHeight);
    const int32_t count = v.installCount ? static_cast<int32_t>(v.installCount) : 1;
    const int32_t width = right - left - node / 2; // the last mark ends at the right edge
    if (ui::draw::live_bar(where, left, y + (node - barH) / 2, width, v.progress, count)) {
        return false;
    }
    static const TextId kNames[] = {T_STEP_DOWNLOAD, T_STEP_DECOMPRESS, T_STEP_MOVE, T_STEP_TEST};
    for (int32_t i = 0; i < static_cast<int32_t>(v.installCount); ++i) {
        const bool done = i < static_cast<int32_t>(v.installIndex) || v.screen == Result ||
                          (v.screen == Review && i == 0);
        const bool current = i == static_cast<int32_t>(v.installIndex) && !done;
        const int32_t from = left + width * i / count, to = left + width * (i + 1) / count;
        lv_obj_t *mark = box(screen, to - node / 2, y, node, node, done ? c.accent : c.dialog,
                             LV_OPA_COVER, LV_RADIUS_CIRCLE);
        if (!mark) {
            return false;
        }
        lv_obj_set_style_border_width(mark, px(2), 0);
        lv_obj_set_style_border_color(mark, lv_color_hex(done || current ? c.accent : c.track), 0);
        if (done && !installCheck(screen, c.foreground, to - node / 2, y, node)) {
            return false;
        }
        const unsigned step = v.installSteps[i];
        if (step < 1 || step > NBT_STEPS) {
            return false;
        }
        if (names) {
            lv_obj_t *name =
                label(screen, text(kNames[step - 1]), where.fonts.line,
                      current ? c.foreground : c.muted, from, y + node + px(3), to - from);
            if (!name) {
                return false;
            }
            lv_obj_set_style_text_align(name, LV_TEXT_ALIGN_CENTER, 0);
        }
    }
    return true;
}

} // namespace draw
} // namespace gui
} // namespace nbt
