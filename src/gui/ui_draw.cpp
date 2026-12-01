// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/ui_draw.hpp"

namespace nbt {
namespace gui {
namespace draw {
namespace {

const int32_t kDialogWidth = 440;
int32_t current = 1;

} // namespace

int32_t densityFor(size_t width, size_t height) {
    return width >= 1280 && height >= 480 ? 2 : 1;
}

void setDensity(int32_t value) {
    current = value >= 2 ? 2 : 1;
}

int32_t density() {
    return current;
}

lv_obj_t *box(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color,
              lv_opa_t opa, int32_t radius) {
    lv_obj_t *obj = lv_obj_create(parent);
    if (!obj) {
        return NULL;
    }
    lv_obj_remove_style_all(obj);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_size(obj, w, h);
    if (opa != LV_OPA_TRANSP) {
        lv_obj_set_style_bg_color(obj, lv_color_hex(color), 0);
        lv_obj_set_style_bg_opa(obj, opa, 0);
        lv_obj_set_style_radius(obj, radius, 0);
    }
    return obj;
}

lv_obj_t *label(lv_obj_t *parent, const char *text, const lv_font_t *font, uint32_t color,
                int32_t x, int32_t y, int32_t width) {
    lv_obj_t *l = (width > 0 && text[0]) ? lv_label_create(parent) : NULL;
    if (!l) {
        return NULL;
    }
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_size(l, width, lv_font_get_line_height(font));
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_label_set_text(l, text);
    lv_obj_set_pos(l, x, y);
    return l;
}

int32_t corner(const Palette &c, int32_t height) {
    return c.radius < 0 || c.radius > height / 2 ? height / 2 : c.radius;
}

int32_t inset(const Palette &c) {
    return px(kMargin / 2) + c.edge + (c.radius < 0 ? px(8) : 0);
}

int spinner(const Palette &c, lv_obj_t *parent, int32_t cx, int32_t cy, int32_t size, int angle) {
    lv_obj_t *arc = lv_arc_create(parent);
    if (!arc) {
        return -1;
    }
    lv_obj_remove_style_all(arc); // no knob, no background: the two arcs only
    lv_obj_set_pos(arc, cx - size / 2, cy - size / 2);
    lv_obj_set_size(arc, size, size);
    lv_arc_set_bg_angles(arc, 0, 360);
    lv_arc_set_angles(arc, static_cast<lv_value_precise_t>(angle),
                      static_cast<lv_value_precise_t>((angle + 100) % 360));
    const int32_t width = size / 9 > 1 ? size / 9 : 2;
    const lv_part_t parts[] = {LV_PART_MAIN, LV_PART_INDICATOR};
    for (size_t i = 0; i < 2; ++i) {
        lv_obj_set_style_arc_width(arc, width, parts[i]);
        lv_obj_set_style_arc_color(arc, lv_color_hex(i ? c.accent : c.track), parts[i]);
        lv_obj_set_style_arc_opa(arc, LV_OPA_COVER, parts[i]);
        lv_obj_set_style_arc_rounded(arc, true, parts[i]);
    }
    return 0;
}

int bar(const Palette &c, lv_obj_t *parent, int32_t x, int32_t y, int32_t width, int progress) {
    const int32_t height = px(kBarHeight), filled = width * progress / 100, r = corner(c, height);
    lv_obj_t *track = box(parent, x, y, width, height, c.track, LV_OPA_COVER, r);
    if (!track || (filled > 0 && !box(track, 0, 0, filled, height, c.accent, LV_OPA_COVER, r))) {
        return -1;
    }
    return 0;
}

lv_obj_t *row(const Palette &c, lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h,
              bool focus, bool action) {
    const bool tiles = c.look == LookTiles;
    lv_obj_t *body = box(parent, x, y, w, h,
                         !focus   ? c.panel
                         : action ? c.actionHighlight
                                  : c.highlight,
                         focus || tiles ? LV_OPA_COVER : LV_OPA_TRANSP, corner(c, h));
    if (!body) {
        return NULL;
    }
    lv_obj_set_scrollable(body, false);
    if (!focus) {
        return body;
    }
    lv_obj_set_style_clip_corner(body, true, 0);
    lv_obj_set_style_bg_grad_color(body, lv_color_hex(c.highlightFade), 0); // a tile: downwards
    lv_obj_set_style_bg_grad_dir(body, tiles ? LV_GRAD_DIR_VER : LV_GRAD_DIR_HOR, 0);
    if ((tiles && !box(body, 0, 0, w, px(1), 0xffffff, LV_OPA_30, 0)) || // light on its top edge
        (c.edge && !box(body, 0, 0, c.edge, h, c.accent, LV_OPA_COVER, 0)) ||
        (c.underline &&
         !box(body, 0, h - c.underline, w, c.underline, c.accent, LV_OPA_COVER, 0))) {
        return NULL;
    }
    return body;
}

int rule(const Palette &c, lv_obj_t *parent, int32_t x, int32_t y, int32_t width, bool rows) {
    if (c.ruled < (rows ? 2 : 1) || width <= 0) {
        return 0;
    }
    lv_obj_t *line = box(parent, x, y, width, px(1), c.rule, LV_OPA_COVER, 0);
    if (!line) {
        return -1;
    }
    lv_obj_set_style_bg_grad_color(line, lv_color_hex(c.background), 0); // fades to the right
    lv_obj_set_style_bg_grad_dir(line, LV_GRAD_DIR_HOR, 0);
    lv_obj_set_style_bg_main_stop(line, 150, 0);
    return 0;
}

int dialog(const Palette &c, lv_obj_t *screen, const Modal *m, const lv_font_t *titleFont,
           const lv_font_t *lineFont, const lv_font_t *itemFont, int32_t width, int32_t height) {
    const int32_t margin = px(kMargin), bar = px(kBarHeight);
    const int32_t boxWidth =
        width - 2 * margin > px(kDialogWidth) ? px(kDialogWidth) : width - 2 * margin;
    const int32_t rowHeight = lv_font_get_line_height(itemFont) + px(8);
    if (!box(screen, 0, 0, width, height, 0x000000, LV_OPA_60, 0)) {
        return -1;
    }
    if (boxWidth < 4 * margin) {
        return 0;
    }
    const int32_t boxHeight =
        margin + lv_font_get_line_height(titleFont) + px(6) + lv_font_get_line_height(lineFont) +
        margin + (m->progress >= 0 ? bar + margin : 0) +
        static_cast<int32_t>(m->itemCount) * rowHeight + (m->itemCount ? margin : 0);
    lv_obj_t *panel =
        box(screen, (width - boxWidth) / 2, height > boxHeight ? (height - boxHeight) / 2 : 0,
            boxWidth, boxHeight, c.dialog, LV_OPA_COVER, c.radius < 0 ? px(18) : c.radius * 2);
    if (!panel) {
        return -1;
    }
    lv_obj_set_style_border_color(panel, lv_color_hex(c.rule), 0);
    lv_obj_set_style_border_width(panel, px(1), 0);
    lv_obj_set_scrollable(panel, false);
    if (c.look != LookGlow && !box(panel, 0, 0, boxWidth, px(3), c.accent, LV_OPA_COVER, 0)) {
        return -1;
    }
    int32_t y = margin;
    label(panel, m->title, titleFont, c.foreground, margin, y, boxWidth - 2 * margin);
    y += lv_font_get_line_height(titleFont) + px(6);
    if (rule(c, panel, margin, y - px(4), boxWidth - 2 * margin, false)) {
        return -1;
    }
    label(panel, m->text, lineFont, c.muted, margin, y, boxWidth - 2 * margin);
    y += lv_font_get_line_height(lineFont) + margin;
    if (m->progress >= 0) {
        if (draw::bar(c, panel, margin, y, boxWidth - 2 * margin, m->progress)) {
            return -1;
        }
        y += bar + margin;
    }
    for (size_t i = 0; i < m->itemCount; ++i, y += rowHeight) {
        lv_obj_t *item = row(c, panel, margin / 2, y, boxWidth - margin, rowHeight - px(2),
                             i == m->focus, false);
        if (!item) {
            return -1;
        }
        label(item, m->items[i], itemFont, c.foreground, inset(c), px(3),
              boxWidth - margin - 2 * inset(c));
    }
    return 0;
}

} // namespace draw
} // namespace gui
} // namespace nbt
