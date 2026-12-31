// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/status_draw.hpp"
#include "nbt/gui/status_page.hpp"
#include "nbt/gui/text.hpp"
#include "nbt/ui/art.hpp"
#include "nbt/ui/draw.hpp"

#include <stdio.h>
#include <string.h>

namespace nbt {
namespace gui {
namespace draw {
namespace {

using ui::draw::box;
using ui::draw::label;
using ui::draw::px;
using ui::draw::row;
typedef ui::Palette Palette;

lv_area_t testHit;
bool testHitValid;

int32_t clampPct(int value, int minVal, int maxVal) {
    return value < minVal ? minVal : value > maxVal ? maxVal : value;
}

bool stickWell(lv_obj_t *parent, const Palette &c, const lv_font_t *font, int32_t x, int32_t y,
               int32_t side, int8_t sx, int8_t sy, const char *caption) {
    const int32_t radius = LV_RADIUS_CIRCLE;
    lv_obj_t *well = box(parent, x, y, side, side, c.panel, LV_OPA_COVER, radius);
    if (!well) {
        return false;
    }
    lv_obj_set_style_border_width(well, px(1), 0);
    lv_obj_set_style_border_color(well, lv_color_hex(c.rule), 0);
    lv_obj_set_style_border_opa(well, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(well, false);
    if (!box(well, side / 2, px(4), px(1), side - px(8), c.rule, LV_OPA_40, 0) ||
        !box(well, px(4), side / 2, side - px(8), px(1), c.rule, LV_OPA_40, 0)) {
        return false;
    }
    const int32_t dot = px(10), travel = (side - dot - px(8)) / 2;
    const int32_t dx = side / 2 + static_cast<int32_t>(sx) * travel / 100 - dot / 2;
    // The pad's y is positive up (nbt/gamepad_wire.h), the screen's down.
    const int32_t dy = side / 2 - static_cast<int32_t>(sy) * travel / 100 - dot / 2;
    const bool moved = sx > 6 || sx < -6 || sy > 6 || sy < -6;
    if (!box(well, dx, dy, dot, dot, moved ? ui::draw::kLive : c.muted, LV_OPA_COVER, radius)) {
        return false;
    }
    lv_obj_t *tag =
        label(parent, caption, font, c.muted, x - px(8), y + side + px(3), side + px(16));
    if (!tag) {
        return false;
    }
    lv_obj_set_style_text_align(tag, LV_TEXT_ALIGN_CENTER, 0);
    return true;
}

bool triggerBar(lv_obj_t *parent, const Palette &c, const lv_font_t *font, int32_t x, int32_t y,
                int32_t w, uint8_t pct, const char *tag) {
    char buf[16];
    snprintf(buf, sizeof(buf), "%s %u%%", tag, static_cast<unsigned>(pct));
    if (!label(parent, buf, font, c.muted, x, y, w)) {
        return false;
    }
    const int32_t barY = y + lv_font_get_line_height(font) + px(3);
    return ui::draw::bar_to(c, parent, x, barY, w, static_cast<int32_t>(pct) * 10) == 0;
}

bool buttonPills(lv_obj_t *parent, const Palette &c, const lv_font_t *font, int32_t x, int32_t y,
                 int32_t maxW, const UiView &v) {
    static const char *const kXbox[] = {"A",  "B",  "X",    "Y",  "LB",   "RB",   "View", "Menu",
                                        "LS", "RS", "Xbox", "Up", "Down", "Left", "Right"};
    static const char *const kSony[] = {"Cross", "Circle", "Square",  "Triangle", "L1",
                                        "R1",    "Share",  "Options", "L3",       "R3",
                                        "PS",    "Up",     "Down",    "Left",     "Right"};
    const bool isSony = v.padFamily == gamepad::DualShock4 || v.padFamily == gamepad::DualSense;
    const int32_t pillH = lv_font_get_line_height(font) + px(6), gap = px(4);
    int32_t cx = x, cy = y;
    for (unsigned i = 0; i < 15; ++i) {
        const char *name =
            isSony ? (i == 6 && v.padFamily == gamepad::DualSense ? "Create" : kSony[i]) : kXbox[i];
        const int32_t pw = ui::draw::text_width(name, font) + px(12);
        if (cx + pw > x + maxW && cx > x) {
            cx = x;
            cy += pillH + gap;
        }
        const bool down = (v.padButtons & (1u << i)) != 0;
        lv_obj_t *pill = box(parent, cx, cy, pw, pillH, down ? c.accent : c.panel, LV_OPA_COVER,
                             ui::draw::corner(c, pillH));
        if (!pill) {
            return false;
        }
        lv_obj_set_style_border_width(pill, px(1), 0);
        lv_obj_set_style_border_color(pill, lv_color_hex(down ? c.accent : c.rule), 0);
        lv_obj_set_style_border_opa(pill, LV_OPA_COVER, 0);
        lv_obj_set_scrollable(pill, false);
        lv_obj_t *cap = label(pill, name, font, down ? c.foreground : c.muted, 0, px(2), pw);
        if (!cap) {
            return false;
        }
        lv_obj_set_style_text_align(cap, LV_TEXT_ALIGN_CENTER, 0);
        cx += pw + gap;
    }
    return true;
}

} // namespace

void resetStatusHits() {
    testHitValid = false;
}

int statusItemAt(int x, int y) {
    return testHitValid && x >= testHit.x1 && x <= testHit.x2 && y >= testHit.y1 && y <= testHit.y2
               ? 0
               : -1;
}

uint32_t statusCardKey(const UiView &v) {
    uint32_t h = 2166136261u;
    const auto mix = [&h](const void *data, size_t size) {
        const unsigned char *p = static_cast<const unsigned char *>(data);
        for (size_t i = 0; i < size; ++i) {
            h = (h ^ p[i]) * 16777619u;
        }
    };
    const int vals[] = {static_cast<int>(v.screen),
                        v.padConnected ? 1 : 0,
                        v.padLx,
                        v.padLy,
                        v.padRx,
                        v.padRy,
                        v.padLt,
                        v.padRt,
                        v.padButtons,
                        v.padFamily,
                        static_cast<int>(v.lineCount),
                        static_cast<int>(v.itemCount)};
    mix(vals, sizeof(vals));
    mix(v.statusOk, sizeof(v.statusOk));
    mix(v.statusVersion, sizeof(v.statusVersion));
    mix(v.lines, sizeof(v.lines[0]) * (v.lineCount < kLines ? v.lineCount : kLines));
    mix(v.items, sizeof(v.items[0]) * (v.itemCount ? 1u : 0u));
    return h;
}

int statusCard(const ui::DrawContext &where, const UiView &v) {
    const Palette &c = where.colors;
    const ui::Fonts &f = where.fonts;
    const int32_t panelX = where.left, panelW = where.right - where.left;
    const size_t rows = v.lineCount < kLines ? v.lineCount : kLines;
    const bool tight = rows > 4;
    const int32_t pad = px(tight ? 9 : 12), lineH = lv_font_get_line_height(f.line);
    const int32_t rowH = lineH + px(tight ? 8 : 12);
    const int32_t btnH = lv_font_get_line_height(f.item) + px(12);
    const int32_t radius = c.radius < 0 ? px(14) : c.radius;
    const int32_t cardH = pad + static_cast<int32_t>(rows) * rowH + px(tight ? 2 : 6) + pad;
    const int32_t gap = px(tight ? 8 : 10);
    const int32_t totalH = cardH + gap + btnH;
    const int32_t avail = where.bottom - where.top;
    const int32_t y0 = where.top + (avail > totalH ? (avail - totalH) / 3 : 0);
    lv_obj_t *card = ui::draw::accented_card(where.screen, c, panelX, y0, panelW, cardH, c.dialog,
                                             radius, px(2), c.accent);
    if (!card) {
        return -1;
    }
    int32_t versionW = 0;
    if (v.statusVersion[0]) {
        versionW = ui::draw::text_width(v.statusVersion, f.line) + px(8);
        label(where.screen, v.statusVersion, f.line, c.muted, panelX + panelW - pad - versionW,
              y0 + pad, versionW);
    }
    const int32_t dot = px(8);
    int32_t ry = y0 + pad;
    for (size_t i = 0; i < rows; ++i, ry += rowH) {
        const bool isPrimary = i < 3;
        const bool isLastError = (i + 1 == rows) && rows >= 4;
        const bool hasDot = isPrimary || isLastError;
        if (hasDot) {
            const bool ok = isPrimary ? v.statusOk[i] : v.statusOk[3];
            const uint32_t dotColor = ok ? ui::draw::kLive : c.action;
            if (!box(where.screen, panelX + pad, ry + (lineH - dot) / 2, dot, dot, dotColor,
                     LV_OPA_COVER, LV_RADIUS_CIRCLE)) {
                return -1;
            }
        }
        const int32_t rightClear = (i == 0 && versionW > 0) ? (versionW + px(12)) : 0;
        const int32_t textW = panelW - 2 * pad - dot - px(10) - rightClear;
        label(where.screen, v.lines[i], f.line, hasDot ? c.foreground : c.muted,
              panelX + pad + dot + px(10), ry, textW);
        const bool nextIsDetail = (i + 1 > 2) && (i + 2 < rows);
        if (i + 1 < rows && !nextIsDetail) {
            box(where.screen, panelX + pad, ry + rowH - px(tight ? 2 : 4), panelW - 2 * pad, px(1),
                c.rule, LV_OPA_40, 0);
        }
    }
    if (v.itemCount) {
        const int32_t by = y0 + cardH + gap;
        lv_obj_t *btn = row(c, where.screen, panelX, by, panelW, btnH, true, false);
        if (!btn) {
            return -1;
        }
        label(btn, v.items[0], f.item, c.foreground, ui::draw::inset(c),
              (btnH - lv_font_get_line_height(f.item)) / 2, panelW - 2 * ui::draw::inset(c));
        testHit = {panelX, by, panelX + panelW - 1, by + btnH - 1};
        testHitValid = true;
    }
    return 0;
}

int gamepadCard(const ui::DrawContext &where, const UiView &v) {
    const Palette &c = where.colors;
    const ui::Fonts &f = where.fonts;
    const int32_t panelX = where.left, panelW = where.right - where.left;
    const int32_t avail = where.bottom - where.top;
    const int32_t pad = px(12), lineH = lv_font_get_line_height(f.line);
    if (!v.padConnected) {
        const int32_t artSz = px(ui::art::kEmpty.size);
        const int32_t midY = where.top + (avail - artSz - lineH * 2) / 2;
        if (ui::draw::play(where, ui::art::kEmpty, panelX + (panelW - artSz) / 2,
                           midY > where.top ? midY : where.top)) {
            return -1;
        }
        int32_t ty = (midY > where.top ? midY : where.top) + artSz + px(6);
        for (size_t i = 0; i < v.lineCount && i < 3; ++i, ty += lineH + px(2)) {
            lv_obj_t *l = label(where.screen, v.lines[i], f.line, i ? c.muted : c.foreground,
                                panelX, ty, panelW);
            if (l) {
                lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
            }
        }
        return 0;
    }
    const int32_t radius = c.radius < 0 ? px(14) : c.radius;
    const int32_t cardH = avail > px(160) ? px(160) : avail;
    const int32_t y0 = where.top + (avail > cardH ? (avail - cardH) / 2 : 0);
    if (!ui::draw::accented_card(where.screen, c, panelX, y0, panelW, cardH, c.dialog, radius,
                                 px(2), c.accent)) {
        return -1;
    }
    if (v.lineCount) {
        label(where.screen, v.lines[0], f.line, c.foreground, panelX + pad, y0 + px(8),
              panelW - 2 * pad);
    }
    const int32_t bodyY = y0 + px(8) + lineH + px(8);
    const int32_t compact = panelW < px(500) ? 1 : 0;
    const int32_t side = px(compact ? 64 : 84);
    const int32_t gap = px(compact ? 10 : 18);
    if (!stickWell(where.screen, c, f.line, panelX + pad, bodyY, side, v.padLx, v.padLy, "L") ||
        !stickWell(where.screen, c, f.line, panelX + pad + side + gap, bodyY, side, v.padRx,
                   v.padRy, "R")) {
        return -1;
    }
    const int32_t rx = panelX + pad + 2 * side + 2 * gap + px(4);
    const int32_t rw = panelX + panelW - pad - rx;
    if (rw > px(60)) {
        const int32_t tw = (rw - px(10)) / 2;
        if (!triggerBar(where.screen, c, f.line, rx, bodyY, tw,
                        static_cast<uint8_t>(clampPct(v.padLt, 0, 100)), "LT") ||
            !triggerBar(where.screen, c, f.line, rx + tw + px(10), bodyY, tw,
                        static_cast<uint8_t>(clampPct(v.padRt, 0, 100)), "RT") ||
            !buttonPills(where.screen, c, f.line, rx, bodyY + lineH + px(22), rw, v)) {
            return -1;
        }
    }
    return 0;
}

} // namespace draw
} // namespace gui
} // namespace nbt
