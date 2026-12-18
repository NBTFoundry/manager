// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/app_icons.hpp"
#include "nbt/gui/install_view.hpp"
#include "nbt/gui/text.hpp"
#include "nbt/install_progress.h"
#include "nbt/ui/draw.hpp"
#include <stdio.h>
#include <string.h>
namespace nbt {
namespace gui {
namespace draw {
namespace {
using ui::draw::box;
using ui::draw::kMargin;
using ui::draw::label;
using ui::draw::px;
using ui::draw::row;
typedef ui::Palette Palette;
lv_area_t hits[2];
bool valid[2];
void hit(unsigned item, int32_t x, int32_t y, int32_t w, int32_t h) {
    hits[item] = {x, y, x + w - 1, y + h - 1};
    valid[item] = true;
}
/* A check, 10 x 7 units, centred in a `side` square at (x, y): short solid
 * bars, without depending on font glyphs. */
bool check(lv_obj_t *parent, uint32_t color, int32_t x, int32_t y, int32_t side) {
    for (int32_t i = -4; i <= 4; ++i) {
        const int32_t sy = i < -1 ? i + 4 : -i + 2;
        if (!box(parent, x + (side - px(10)) / 2 + px(i + 4), y + (side - px(7)) / 2 + px(sy + 2),
                 px(2), px(2), color, LV_OPA_COVER, 0)) {
            return false;
        }
    }
    return true;
}
bool symbol(lv_obj_t *parent, uint32_t color, int32_t x, int32_t y, bool cancel) {
    const int32_t side = px(22);
    lv_obj_t *circle = box(parent, x, y, side, side, 0xffffff, LV_OPA_10, LV_RADIUS_CIRCLE);
    if (!circle) {
        return false;
    }
    lv_obj_set_style_border_width(circle, px(1), 0);
    lv_obj_set_style_border_color(circle, lv_color_hex(color), 0);
    lv_obj_set_style_border_opa(circle, LV_OPA_40, 0);
    if (!cancel) {
        return check(parent, color, x, y, side);
    }
    // A cross, 10 x 10 units, centred like the check.
    const int32_t cx = x + (side - px(10)) / 2 + px(4), cy = y + (side - px(10)) / 2 + px(4);
    for (int32_t i = -4; i <= 4; ++i) {
        if (!box(parent, cx + px(i), cy + px(i), px(2), px(2), color, LV_OPA_COVER, 0) ||
            !box(parent, cx + px(i), cy - px(i), px(2), px(2), color, LV_OPA_COVER, 0)) {
            return false;
        }
    }
    return true;
}
bool button(lv_obj_t *screen, const Palette &c, const UiView &v, const lv_font_t *font,
            unsigned item, bool cancel, int32_t x, int32_t y, int32_t w, int32_t h) {
    const bool focus = v.focus == item;
    lv_obj_t *body = row(c, screen, x, y, w, h, focus, false);
    if (!body) {
        return false;
    }
    if (!focus) {
        lv_obj_set_style_bg_color(body, lv_color_hex(c.track), 0);
        lv_obj_set_style_bg_grad_color(body, lv_color_hex(c.panel), 0);
        lv_obj_set_style_bg_grad_dir(body, LV_GRAD_DIR_VER, 0);
        lv_obj_set_style_bg_opa(body, LV_OPA_COVER, 0);
    }
    lv_obj_set_style_border_color(body, lv_color_hex(focus ? c.accent : c.rule), 0);
    lv_obj_set_style_border_width(body, px(1), 0);
    lv_obj_set_style_border_opa(body, LV_OPA_COVER, 0);
    hit(item, x, y, w, h);
    if (!font) { // bare: the caller's picture says it
        return true;
    }
    const int32_t line = lv_font_get_line_height(font);
    const int32_t symbolY = (h - line - px(25)) / 2;
    if (!symbol(body, c.foreground, (w - px(22)) / 2, symbolY, cancel)) {
        return false;
    }
    lv_obj_t *caption =
        label(body, v.items[item], font, c.foreground, px(3), symbolY + px(25), w - px(6));
    if (!caption) {
        return false;
    }
    lv_obj_set_style_text_align(caption, LV_TEXT_ALIGN_CENTER, 0);
    return true;
}
/* The steps as one bar: each has its part of it, with its name under it and
 * a mark at its end, lit once the step is done. The bar fills by itself
 * (ui::draw::live_bar); `names` false leaves the bar and its marks. */
bool timeline(const ui::DrawContext &where, const UiView &v, int32_t left, int32_t right, int32_t y,
              bool names) {
    const Palette &c = where.colors;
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
        if (done && !check(screen, c.foreground, to - node / 2, y, node)) {
            return false;
        }
        const unsigned step = v.installSteps[i];
        if (step < 1 || step > NBT_STEPS) {
            return false;
        }
        if (names) {
            lv_obj_t *name = label(screen, text(kNames[step - 1]), where.fonts.line,
                                   current ? c.foreground : c.muted, from, y + node + px(3),
                                   to - from - node / 2);
            if (!name) {
                return false;
            }
            lv_obj_set_style_text_align(name, LV_TEXT_ALIGN_CENTER, 0);
        }
    }
    return true;
}
} // namespace
} // namespace draw
const ui::Art *installArt(const UiView &v) {
    if (!v.installCard || (v.screen != Result && v.screen != Progress)) {
        return NULL;
    }
    if (v.screen == Result) {
        return &ui::art::kSuccess;
    }
    switch (v.installIndex < v.installCount ? v.installSteps[v.installIndex] : NBT_STEP_NONE) {
    case NBT_STEP_DOWNLOAD:
        return &ui::art::kDownload;
    case NBT_STEP_DECOMPRESS:
        return &ui::art::kUnpack;
    case NBT_STEP_MOVE:
        return &ui::art::kInstall;
    case NBT_STEP_TEST:
        return &ui::art::kCheck;
    }
    return NULL;
}
namespace draw {
void resetInstallHits() {
    valid[0] = valid[1] = false;
}
int installItemAt(int x, int y) {
    for (unsigned i = 0; i < 2; ++i) {
        if (valid[i] && x >= hits[i].x1 && x <= hits[i].x2 && y >= hits[i].y1 && y <= hits[i].y2) {
            return static_cast<int>(i);
        }
    }
    return -1;
}
int installCard(const ui::DrawContext &where, const UiView &v) {
    lv_obj_t *screen = where.screen;
    const Palette &c = where.colors;
    const ui::Fonts &fonts = where.fonts;
    // Many notes (a dense permission review): a lower head, the bar without names.
    const bool compact = v.lineCount > 2;
    const int32_t line = lv_font_get_line_height(fonts.line);
    const int32_t titleH = lv_font_get_line_height(fonts.title);
    const int32_t art = px(compact ? 44 : 64), buttonWidth = px(86), gap = px(6), pad = px(12);
    const int32_t steps = px(22) + (compact ? 0 : px(3) + line);
    const int32_t under = px(compact ? 12 : 18); // the head's rule, and room on both its sides
    // One panel in the room under the title rule (a list would start lower).
    // Head and bar keep their place from the first byte to the end: notes
    // make the panel longer, and it starts where one with two still fits.
    const int32_t room = where.bottom - where.top + px(2);
    const int32_t base = pad + art + under + steps + pad;
    const int32_t noted = static_cast<int32_t>(v.lineCount) * line + (v.lineCount ? px(8) : 0);
    const int32_t height = base + noted > room ? room : base + noted;
    const int32_t reserve = noted > 2 * line + px(8) ? noted : 2 * line + px(8);
    const int32_t middle = (room - base) / 2, fits = room - base - reserve;
    const int32_t panelY = where.top - px(2) + (fits < 0 ? 0 : middle < fits ? middle : fits);
    const int32_t radius = c.radius < 0 ? px(18) : c.radius * 2;
    lv_obj_t *panel = box(screen, px(kMargin), panelY, where.right - px(kMargin), height, c.dialog,
                          LV_OPA_COVER, radius);
    if (!panel) {
        return -1;
    }
    lv_obj_set_style_border_color(panel, lv_color_hex(c.rule), 0);
    lv_obj_set_style_border_width(panel, px(1), 0);
    lv_obj_set_scrollable(panel, false);
    if (c.look != ui::kLookGlow &&
        !box(panel, 0, 0, where.right - px(kMargin), px(3), c.accent, LV_OPA_COVER, 0)) {
        return -1;
    }
    const int32_t left = px(kMargin) + pad, right = where.right - pad, width = right - left;
    const int32_t y = panelY + pad;
    const int32_t actions = 2 * buttonWidth + gap;
    const int32_t nameX = left + art + px(14), nameWidth = right - actions - nameX - px(12);
    // No version: the package is not known yet (it still arrives), a parcel its icon.
    const bool known = v.installVersion[0] != 0;
    const ui::Art *moving = installArt(v);
    const lv_image_dsc_t *icon = known ? appIconPreview(v.installIcon) : NULL;
    if (icon) {
        lv_obj_t *image = lv_image_create(screen);
        if (!image) {
            return -1;
        }
        lv_image_set_src(image, icon);
        lv_image_set_scale(image, static_cast<uint32_t>(art * 256 / 128));
        lv_image_set_pivot(image, 0, 0);
        lv_obj_set_pos(image, left, y);
    } else {
        lv_obj_t *tile = box(screen, left, y, art, art, c.track, LV_OPA_COVER, px(6));
        char initial[] = {v.installName[0], 0};
        if (!tile) {
            return -1;
        }
        if (known) {
            lv_obj_t *mark =
                label(tile, initial, fonts.title, c.foreground, 0, (art - titleH) / 2, art);
            if (!mark) {
                return -1;
            }
            lv_obj_set_style_text_align(mark, LV_TEXT_ALIGN_CENTER, 0);
        } else { // a closed parcel: its outline, the lid's line and the tape
            const int32_t w = art / 2, h = art * 2 / 5, bx = (art - w) / 2, by = (art - h) / 2;
            lv_obj_t *parcel = box(tile, bx, by, w, h, c.track, LV_OPA_TRANSP, px(2));
            if (!parcel || !box(tile, bx, by + h / 3, w, px(2), c.muted, LV_OPA_COVER, 0) ||
                !box(tile, (art - px(6)) / 2, by, px(6), h / 3, c.muted, LV_OPA_COVER, 0)) {
                return -1;
            }
            lv_obj_set_style_border_width(parcel, px(2), 0);
            lv_obj_set_style_border_color(parcel, lv_color_hex(c.muted), 0);
        }
    }
    const int32_t nameY = y + (art - titleH - line - px(2)) / 2;
    if (!label(screen, v.installName, fonts.title, c.foreground, nameX,
               known ? nameY : y + (art - titleH) / 2, nameWidth) ||
        (known && !label(screen, v.installVersion, fonts.line, c.muted, nameX,
                         nameY + titleH + px(2), nameWidth))) {
        return -1;
    }
    // Right of the name: the answers, or how far it is (the step's picture,
    // the percentage, the step), or the one button with the success in it.
    const int32_t pictureY = moving ? y + (art - px(moving->size)) / 2 : y;
    if (v.screen == Review) {
        if (!button(screen, c, v, fonts.line, 1, false, right - actions, y, buttonWidth, art) ||
            !button(screen, c, v, fonts.line, 0, true, right - buttonWidth, y, buttonWidth, art)) {
            return -1;
        }
    } else if (v.screen == Result) {
        // The picture is the button's face, all in the foreground: its ring
        // would not show on a cursor of the accent. A low head keeps the word.
        const bool face = moving && px(moving->size) + px(8) <= art;
        Palette light = c;
        light.accent = c.foreground;
        const ui::DrawContext on = {where.screen, light,        where.fonts, where.left, where.top,
                                    where.right,  where.bottom, where.focus, where.kit};
        if (!button(screen, c, v, face ? NULL : fonts.line, 0, false, right - buttonWidth, y,
                    buttonWidth, art) ||
            (face &&
             ui::draw::play(on, *moving, right - (buttonWidth + px(moving->size)) / 2, pictureY))) {
            return -1;
        }
    } else {
        char percent[16];
        snprintf(percent, sizeof(percent), "%d%%", v.progress);
        const int32_t textW = px(104), textX = right - textW;
        lv_obj_t *figure = label(screen, percent, fonts.title, c.foreground, textX, nameY, textW);
        lv_obj_t *status =
            label(screen, v.stepLabel, fonts.line, c.muted, textX, nameY + titleH + px(2), textW);
        if (!figure || !status ||
            (moving &&
             ui::draw::play(where, *moving, textX - px(4) - px(moving->size), pictureY))) {
            return -1;
        }
        lv_obj_set_style_text_align(figure, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_style_text_align(status, LV_TEXT_ALIGN_RIGHT, 0);
    }
    if (ui::draw::rule(c, screen, left, y + art + under / 2, width, false)) {
        return -1;
    }
    int32_t noteY = y + art + under + steps + px(8);
    for (size_t i = 0; i < v.lineCount; ++i, noteY += line) {
        if (!label(screen, v.lines[i], fonts.line, c.muted, left, noteY, width)) {
            return -1;
        }
    }
    return timeline(where, v, left, right, y + art + under, !compact) ? 0 : -1;
}
} // namespace draw
} // namespace gui
} // namespace nbt
