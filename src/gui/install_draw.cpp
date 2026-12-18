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
using ui::draw::bar;
using ui::draw::box;
using ui::draw::kMargin;
using ui::draw::label;
using ui::draw::px;
using ui::draw::row;
using ui::draw::spinner;
typedef ui::Palette Palette;
lv_area_t hits[2];
bool valid[2];
void hit(unsigned item, int32_t x, int32_t y, int32_t w, int32_t h) {
    hits[item] = {x, y, x + w - 1, y + h - 1};
    valid[item] = true;
}
bool symbol(lv_obj_t *parent, uint32_t color, int32_t x, int32_t y, bool cancel) {
    const int32_t side = px(22), center = side / 2;
    lv_obj_t *circle = box(parent, x, y, side, side, 0xffffff, LV_OPA_10, LV_RADIUS_CIRCLE);
    if (!circle) {
        return false;
    }
    lv_obj_set_style_border_width(circle, px(1), 0);
    lv_obj_set_style_border_color(circle, lv_color_hex(color), 0);
    lv_obj_set_style_border_opa(circle, LV_OPA_40, 0);
    // Draw the marks as short solid bars, without depending on font glyphs.
    for (int32_t i = -4; i <= 4; ++i) {
        const int32_t sy = cancel ? i : (i < -1 ? i + 4 : -i + 2);
        // The check is 10 x 7 units. Center its bounds on the circle itself;
        // children of the bordered circle inherit an extra border inset.
        lv_obj_t *markParent = cancel ? circle : parent;
        const int32_t markX = cancel ? center + px(i) : x + (side - px(10)) / 2 + px(i + 4);
        const int32_t markY = cancel ? center + px(sy) : y + (side - px(7)) / 2 + px(sy + 2);
        if (!box(markParent, markX, markY, px(2), px(2), color, LV_OPA_COVER, 0) ||
            (cancel &&
             !box(circle, center + px(i), center - px(i), px(2), px(2), color, LV_OPA_COVER, 0))) {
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
    hit(item, x, y, w, h);
    return true;
}
bool progress(lv_obj_t *screen, const Palette &c, const UiView &v, const ui::Fonts &fonts,
              int32_t left, int32_t right, int32_t bottom) {
    const int32_t line = lv_font_get_line_height(fonts.line), width = right - left;
    const bool compact = v.lineCount > 2;
    const int32_t top = bottom - (compact ? line + px(22) : line * 3 + px(44));
    char percent[16];
    snprintf(percent, sizeof(percent), "%d%%", v.progress);
    if (!label(screen, text(compact ? T_INSTALL_APPROVAL : T_INSTALL_PROGRESS), fonts.line,
               c.foreground, left, top, width - px(50)) ||
        !label(screen, percent, fonts.line, c.muted, right - px(44), top, px(44)) ||
        bar(c, screen, left, top + line + px(4), width, v.progress)) {
        return false;
    }
    if (compact) {
        const int32_t thinY = top + line + px(16);
        return box(screen, left, thinY, width, px(3), c.track, LV_OPA_COVER, 0) &&
               (!v.stepProgress || box(screen, left, thinY, width * v.stepProgress / 100, px(3),
                                       c.muted, LV_OPA_COVER, 0));
    }
    const int32_t stepY = top + line + px(20);
    const char *status = v.screen == Review ? text(T_INSTALL_APPROVAL) : v.stepLabel;
    if (!label(screen, status, fonts.line, c.muted, left, stepY, width)) {
        return false;
    }
    const int32_t thinY = stepY + line + px(4), thinH = px(4);
    if (!box(screen, left, thinY, width, thinH, c.track, LV_OPA_COVER, 0) ||
        (v.stepProgress > 0 && !box(screen, left, thinY, width * v.stepProgress / 100, thinH,
                                    c.muted, LV_OPA_COVER, 0))) {
        return false;
    }
    static const TextId names[] = {T_STEP_DOWNLOAD, T_STEP_DECOMPRESS, T_STEP_MOVE, T_STEP_TEST};
    const int32_t phaseY = thinY + thinH + px(9);
    for (unsigned i = 0; i < v.installCount; ++i) {
        const bool done =
            i < v.installIndex || v.screen == Result || (v.screen == Review && i == 0);
        const bool current = i == v.installIndex && !done;
        const int32_t x =
            left + width * static_cast<int32_t>(i) / static_cast<int32_t>(v.installCount);
        const int32_t w = width / static_cast<int32_t>(v.installCount) - px(5);
        const uint32_t color = current ? c.foreground : c.muted;
        if (!box(screen, x, phaseY, w, px(1),
                 current ? c.accent
                 : done  ? c.muted
                         : c.track,
                 LV_OPA_COVER, 0)) {
            return false;
        }
        if (done && !symbol(screen, c.muted, x, phaseY + px(4), false)) {
            return false;
        }
        const unsigned step = v.installSteps[i];
        if (step < 1 || step > NBT_STEPS ||
            !label(screen, text(names[step - 1]), fonts.line, color, x + (done ? px(27) : 0),
                   phaseY + px(6), w - (done ? px(27) : 0))) {
            return false;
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
    // The card starts right under the title rule, above where a list would.
    const int32_t right = where.right, top = where.top - px(6), bottom = where.bottom;
    const int32_t left = px(kMargin), width = right - left;
    const int32_t art = px(v.lineCount > 2 ? 40 : 54), buttonWidth = px(86), gap = px(6),
                  y = top + px(8);
    // Right of the name: two buttons, a step's picture and name, or the
    // success and OK.
    const ui::Art *moving = installArt(v);
    const int32_t actions = v.screen == Review || v.screen == Progress
                                ? 2 * buttonWidth + gap
                                : buttonWidth + gap + px(ui::art::kSuccess.size);
    const int32_t nameX = left + art + px(12), nameWidth = right - actions - nameX - px(12);
    const lv_image_dsc_t *icon = appIconPreview(v.installIcon);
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
        lv_obj_t *tile = box(screen, left, y, art, art, c.track, LV_OPA_COVER, px(5));
        char initial[] = {v.installName[0], 0};
        lv_obj_t *mark = tile ? label(tile, initial, fonts.title, c.foreground, 0,
                                      (art - lv_font_get_line_height(fonts.title)) / 2, art)
                              : NULL;
        if (!mark) {
            return -1;
        }
        lv_obj_set_style_text_align(mark, LV_TEXT_ALIGN_CENTER, 0);
    }
    if (!label(screen, v.installName, fonts.title, c.foreground, nameX, y + px(3), nameWidth) ||
        !label(screen, v.installVersion, fonts.line, c.muted, nameX, y + px(34), nameWidth)) {
        return -1;
    }
    if (v.screen == Review) {
        if (!button(screen, c, v, fonts.line, 1, false, right - actions, y, buttonWidth, art) ||
            !button(screen, c, v, fonts.line, 0, true, right - buttonWidth, y, buttonWidth, art)) {
            return -1;
        }
    } else if (v.screen == Result) {
        if (!button(screen, c, v, fonts.line, 0, false, right - buttonWidth, y, buttonWidth, art) ||
            (moving &&
             ui::draw::play(where, *moving, right - actions, y + (art - px(moving->size)) / 2))) {
            return -1;
        }
    } else {
        if (moving ? ui::draw::play(where, *moving, right - (actions + px(moving->size)) / 2,
                                    y + px(34) - px(moving->size))
                   : spinner(c, screen, right - actions / 2, y + px(17), px(22), v.spinAngle)) {
            return -1;
        }
        lv_obj_t *status =
            label(screen, v.stepLabel, fonts.line, c.muted, right - actions, y + px(34), actions);
        if (!status) {
            return -1;
        }
        lv_obj_set_style_text_align(status, LV_TEXT_ALIGN_CENTER, 0);
    }
    const int32_t line = lv_font_get_line_height(fonts.line);
    int32_t noteY = y + art + px(7);
    for (size_t i = 0; i < v.lineCount; ++i, noteY += line) {
        if (!label(screen, v.lines[i], fonts.line, c.muted, left, noteY, width)) {
            return -1;
        }
    }
    // Dense permission reviews retain all warnings and use compact progress.
    if (!progress(screen, c, v, fonts, left, right, bottom)) {
        return -1;
    }
    return 0;
}
} // namespace draw
} // namespace gui
} // namespace nbt
