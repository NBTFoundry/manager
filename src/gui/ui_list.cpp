// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/ui_list.hpp"
#include "nbt/gui/app_menu_draw.hpp"

#include <string.h>

namespace nbt {
namespace gui {
namespace draw {
namespace {

const int32_t kScrollbarWidth = 6, kScrollbarGap = 6;
int32_t listScroll;
size_t listCount, listRows;
char listTitle[kTextMax + 1];
// Where the last frame drew its list, for touches (UiRenderer::itemAt).
int32_t hitTop, hitRow, hitHeight, hitRight;

} // namespace

void resetListHit() {
    hitRow = 0;
}

int listItemAt(int x, int y) {
    if (hitRow <= 0 || x < 0 || x >= hitRight || y < hitTop || y >= hitTop + hitHeight) {
        return -1;
    }
    const int32_t item = (y - hitTop + listScroll) / hitRow;
    return item >= 0 && static_cast<size_t>(item) < listCount ? static_cast<int>(item) : -1;
}

int listRowHeight() {
    return hitRow > 0 ? static_cast<int>(hitRow) : static_cast<int>(px(30));
}

int renderList(lv_obj_t *screen, const UiView *v, const lv_font_t *itemFont, int32_t textRight,
               int32_t y, size_t frameHeight, const Palette &colors, redraw::Drawn &next) {
    const size_t count = v->appViewSelector ? v->appTiles : v->itemCount;
    const int32_t rowHeight = lv_font_get_line_height(itemFont) + px(8);
    const int32_t margin = px(kMargin), bar = px(kScrollbarWidth), barGap = px(kScrollbarGap);
    size_t rows = y < static_cast<int32_t>(frameHeight)
                      ? (frameHeight - static_cast<size_t>(y)) / static_cast<size_t>(rowHeight)
                      : 0;
    rows = rows > count ? count : rows;
    if (!rows || textRight <= margin / 2 + 2 * margin + bar + barGap) {
        return 0;
    }
    const bool overflow = rows < count;
    const int32_t gutter = draw::gutter(colors); // left of the rows: the focused one's mark
    const int32_t listWidth = textRight;
    const int32_t rowWidth = listWidth - gutter - (overflow ? bar + barGap : 0);
    const int32_t listHeight = static_cast<int32_t>(rows) * rowHeight;
    lv_obj_t *focused = NULL;
    if (overflow && !box(screen, textRight - bar, y, bar, listHeight, colors.track, LV_OPA_COVER,
                         draw::corner(colors, bar))) {
        return -1;
    }
    lv_obj_t *list = box(screen, 0, y, listWidth, listHeight, 0, LV_OPA_TRANSP, 0);
    if (!list) {
        return -1;
    }
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list, overflow ? LV_SCROLLBAR_MODE_ON : LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_width(list, bar, LV_PART_SCROLLBAR);
    lv_obj_set_style_pad_right(list, 0, LV_PART_SCROLLBAR);
    lv_obj_set_style_pad_ver(list, 0, LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_color(list, lv_color_hex(colors.muted), LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_opa(list, LV_OPA_COVER, LV_PART_SCROLLBAR);
    lv_obj_set_style_radius(list, draw::corner(colors, bar), LV_PART_SCROLLBAR);
    for (size_t i = 0; i < count; ++i) {
        const bool isAction = v->itemStyle[i] == ItemAction;
        const bool isFocus = i == v->focus;
        lv_obj_t *row = box(list, 0, static_cast<int32_t>(i) * rowHeight, gutter + rowWidth,
                            rowHeight, 0, LV_OPA_TRANSP, 0);
        const bool moving = isFocus && v->appPicked;
        lv_obj_t *body =
            !row ? NULL
            : moving || (v->appViewSelector && v->appActive[i])
                ? activeApp(colors, row, gutter, 0, rowWidth, rowHeight - px(2), isFocus, moving)
                : draw::row(colors, row, gutter, 0, rowWidth, rowHeight - px(2), isFocus, isAction);
        if (!body || (isFocus ? draw::mark(colors, row, body, rowWidth, rowHeight - px(2))
                              : (i + 1 != v->focus &&
                                 draw::rule(colors, row, gutter + margin / 2, rowHeight - px(1),
                                            rowWidth - margin, true)))) {
            return -1;
        }
        lv_obj_set_scrollable(row, false);
        if (isFocus) {
            focused = row;
        }
        label(body, v->items[i], itemFont,
              (!isFocus && isAction) ? colors.action : colors.foreground, draw::inset(colors),
              px(3), rowWidth - margin / 2 - 2 * draw::inset(colors));
    }
    lv_obj_update_layout(list);
    if (overflow && !strcmp(listTitle, v->title) && listCount == count && listRows == rows) {
        lv_obj_scroll_to_y(list, listScroll, LV_ANIM_OFF);
    }
    if (focused) {
        lv_obj_scroll_to_view(focused, LV_ANIM_OFF);
    }
    listScroll = lv_obj_get_scroll_y(list);
    hitTop = y;
    hitRow = rowHeight;
    hitHeight = listHeight;
    hitRight = listWidth;
    memcpy(listTitle, v->title, sizeof(listTitle));
    listCount = count;
    listRows = rows;
    redraw::setList(next, *v, y, listWidth, rowHeight, rows, listScroll);
    return 0;
}

} // namespace draw
} // namespace gui
} // namespace nbt
