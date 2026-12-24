// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/app_icons.hpp"
#include "nbt/gui/install_card_helpers.hpp"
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
bool buttonBody(lv_obj_t *screen, const Palette &c, unsigned item, int32_t x, int32_t y, int32_t w,
                int32_t h) {
    lv_obj_t *body = box(screen, x, y, w, h, c.track, LV_OPA_COVER, ui::draw::corner(c, h));
    if (!body) {
        return false;
    }
    lv_obj_set_style_bg_grad_color(body, lv_color_hex(c.panel), 0);
    lv_obj_set_style_bg_grad_dir(body, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_border_color(body, lv_color_hex(c.rule), 0);
    lv_obj_set_style_border_width(body, px(1), 0);
    lv_obj_set_style_border_opa(body, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(body, false);
    hit(item, x, y, w, h);
    return true;
}
bool buttonLabel(lv_obj_t *screen, const Palette &c, const UiView &v, const lv_font_t *font,
                 unsigned item, InstallSymbolKind symbol, int32_t x, int32_t y, int32_t w,
                 int32_t h) {
    const int32_t line = lv_font_get_line_height(font);
    const int32_t symbolY = y + (h - line - px(24)) / 2;
    if (!installSymbol(screen, c.foreground, x + (w - px(22)) / 2, symbolY, symbol)) {
        return false;
    }
    lv_obj_t *caption =
        label(screen, v.items[item], font, c.foreground, x + px(3), symbolY + px(24), w - px(6));
    if (!caption) {
        return false;
    }
    lv_obj_set_style_text_align(caption, LV_TEXT_ALIGN_CENTER, 0);
    return true;
}
bool actionButtons(const ui::DrawContext &where, const Palette &accentC, const UiView &v,
                   const lv_font_t *font, int32_t right, int32_t y, int32_t bw, int32_t bh,
                   int32_t gap, bool two, InstallSymbolKind leftSymbol,
                   InstallSymbolKind rightSymbol) {
    const int32_t rx = right - bw, lx = rx - gap - bw;
    if (two && !buttonBody(where.screen, where.colors, 1, lx, y, bw, bh)) {
        return false;
    }
    if (!buttonBody(where.screen, where.colors, 0, rx, y, bw, bh)) {
        return false;
    }
    const lv_area_t target = (two && v.focus == 1) ? lv_area_t{lx, y, lx + bw - 1, y + bh - 1}
                                                   : lv_area_t{rx, y, rx + bw - 1, y + bh - 1};
    lv_opa_t opa = LV_OPA_COVER;
    const uint32_t space = static_cast<uint32_t>(v.screen) * 17u + (two ? 2u : 1u);
    const lv_area_t at = ui::draw::slide_cursor(where, space, target, &opa);
    lv_obj_t *focus = row(accentC, where.screen, at.x1, at.y1, bw, bh, true, false);
    if (!focus) {
        return false;
    }
    lv_obj_set_style_border_color(focus, lv_color_hex(accentC.accent), 0);
    lv_obj_set_style_border_width(focus, px(1), 0);
    lv_obj_set_style_border_opa(focus, LV_OPA_COVER, 0);
    lv_obj_set_style_opa(focus, opa, 0);
    if (two && !buttonLabel(where.screen, accentC, v, font, 1, leftSymbol, lx, y, bw, bh)) {
        return false;
    }
    return buttonLabel(where.screen, accentC, v, font, 0, rightSymbol, rx, y, bw, bh);
}
} // namespace
} // namespace draw
const ui::Art *installArt(const UiView &v) {
    if (!v.installCard || v.screen != Progress) {
        return NULL;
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
// The buttons' width: wider for a long word (Japanese "Install"), never cut.
int32_t buttonWidth(const UiView &v, const lv_font_t *font, bool narrow) {
    int32_t w = px(narrow ? 68 : 86);
    for (size_t i = 0; i < v.itemCount && i < 2; ++i) {
        const int32_t needed = ui::draw::text_width(v.items[i], font) + px(8);
        w = needed > w ? needed : w;
    }
    return w;
}
int installCard(const ui::DrawContext &where, const UiView &v) {
    lv_obj_t *screen = where.screen;
    const Palette &c = where.colors;
    const ui::Fonts &fonts = where.fonts;
    const bool isResult = v.screen == Result;
    const int32_t panelX = where.left, panelW = where.right - where.left;
    const bool narrow = panelW < px(500);
    const bool compact = v.lineCount > 2;
    const int32_t line = lv_font_get_line_height(fonts.line);
    const int32_t titleH = lv_font_get_line_height(fonts.title);
    const int32_t art = px(narrow ? (compact ? 40 : 52) : (compact ? 44 : 64));
    const int32_t buttonW = buttonWidth(v, fonts.line, narrow), gap = px(6),
                  pad = px(narrow ? 10 : 12);
    const int32_t steps = px(22) + (compact ? 0 : px(3) + line);
    const int32_t under = px(compact ? 12 : 18);
    // Fixed vertical anchor across phases, strictly inside [where.top, where.bottom].
    const int32_t room = where.bottom - where.top;
    const int32_t refBase = px(12) + px(64) + px(18) + (px(22) + px(3) + line) + px(12);
    const int32_t reserve = 2 * line + px(8);
    const int32_t fits = room - refBase - reserve, middle = (room - refBase) / 2;
    const int32_t panelY = where.top + (fits < 0 ? 0 : middle < fits ? middle : fits);
    const int32_t base = pad + art + under + steps + pad + (v.countdown >= 0 ? px(12) : 0);
    const int32_t noted = static_cast<int32_t>(v.lineCount) * line + (v.lineCount ? px(8) : 0);
    const int32_t maxH = where.bottom - panelY;
    const int32_t height = base + noted > maxH ? maxH : base + noted;
    const int32_t radius = c.radius < 0 ? px(18) : c.radius * 2;
    const uint32_t cardAccent = isResult ? ui::draw::kLive : c.accent;
    if (!ui::draw::accented_card(screen, c, panelX, panelY, panelW, height, c.dialog, radius, px(3),
                                 cardAccent)) {
        return -1;
    }
    const int32_t left = panelX + pad, right = panelX + panelW - pad, width = right - left;
    const int32_t y = panelY + pad;
    const int32_t actions =
        (v.screen == Review || (isResult && v.resultLaunch)) ? 2 * buttonW + gap : buttonW;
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
    } else if (known) {
        if (!ui::draw::fallback_icon(screen, c, fonts.title, left, y, art, v.installName)) {
            return -1;
        }
    } else if (!installParcel(screen, c, left, y, art)) {
        return -1;
    }
    const int32_t nameX = left + art + px(narrow ? 10 : 14);
    const int32_t nameY = y + (art - titleH - line - px(2)) / 2;
    int32_t rightUsed = actions;
    Palette accentC = c;
    if (isResult) {
        accentC.accent = ui::draw::kLive;
    }
    const ui::DrawContext stepWhere = {where.screen, accentC,     where.fonts,
                                       where.left,   where.top,   where.right,
                                       where.bottom, where.focus, where.kit};
    if (v.screen == Review) {
        if (!actionButtons(where, c, v, fonts.line, right, y, buttonW, art, gap, true, SymbolCheck,
                           SymbolCancel)) {
            return -1;
        }
    } else if (isResult) {
        if (!actionButtons(where, accentC, v, fonts.line, right, y, buttonW, art, gap,
                           v.resultLaunch, SymbolOpen, SymbolCheck)) {
            return -1;
        }
    } else {
        char percent[16];
        snprintf(percent, sizeof(percent), "%d%%", v.progress);
        const int32_t pw = ui::draw::text_width(percent, fonts.title);
        const int32_t sw = ui::draw::text_width(v.stepLabel, fonts.line);
        const int32_t minW = px(narrow ? 82 : 104);
        const int32_t textW =
            (pw > sw ? pw : sw) + px(8) > minW ? (pw > sw ? pw : sw) + px(8) : minW;
        const int32_t textX = right - textW;
        const int32_t artRoom = moving ? px(moving->size) + px(4) : 0;
        rightUsed = textW + artRoom;
        lv_obj_t *figure = label(screen, percent, fonts.title, c.foreground, textX, nameY, textW);
        lv_obj_t *status =
            label(screen, v.stepLabel, fonts.line, c.muted, textX, nameY + titleH + px(2), textW);
        const int32_t pictureY = moving ? y + (art - px(moving->size)) / 2 : y;
        if (!figure || !status ||
            (moving && ui::draw::play(where, *moving, textX - artRoom, pictureY))) {
            return -1;
        }
        lv_obj_set_style_text_align(figure, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_style_text_align(status, LV_TEXT_ALIGN_RIGHT, 0);
    }
    const int32_t nameW = right - rightUsed - nameX - px(8);
    if (nameW > px(16)) {
        const lv_font_t *nameFont =
            ui::draw::text_width(v.installName, fonts.title) > nameW ? fonts.item : fonts.title;
        const int32_t nameH = lv_font_get_line_height(nameFont);
        const int32_t appNameY =
            known ? y + (art - nameH - line - px(2)) / 2 : y + (art - nameH) / 2;
        if (!label(screen, v.installName, nameFont, c.foreground, nameX, appNameY, nameW) ||
            (known && !label(screen, v.installVersion, fonts.line, c.muted, nameX,
                             appNameY + nameH + px(2), nameW))) {
            return -1;
        }
    }
    if (!box(screen, left, y + art + under / 2, width, px(1), c.rule, LV_OPA_50, 0)) {
        return -1;
    }
    int32_t noteY = y + art + under + steps + px(8);
    for (size_t i = 0; i < v.lineCount && noteY + line <= panelY + height - px(8);
         ++i, noteY += line) {
        if (!label(screen, v.lines[i], fonts.line, c.muted, left, noteY, width)) {
            return -1;
        }
    }
    if (v.countdown >= 0 && ui::draw::countdown_bar(where, left, panelY + height - px(8), width,
                                                    v.countdown, ui::draw::kLive)) {
        return -1;
    }
    return installTimeline(stepWhere, v, left, right, y + art + under, !compact) ? 0 : -1;
}
} // namespace draw
} // namespace gui
} // namespace nbt
