// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/app_menu_draw.hpp"

#include "nbt/gui/app_icons.hpp"
#include "nbt/gui/app_menu.hpp"
#include "nbt/gui/text.hpp"

#include <string.h>

namespace nbt {
namespace gui {
namespace draw {
namespace {

bool validHit[kItems];
lv_area_t hits[kItems];
size_t firstRow, lastCount;
bool nameOverflows;
char lastName[kItemTextMax + 1];
uint64_t focusMs;
const uint32_t kActive = 0x203a36, kMoving = 0x55391d, kMoveEdge = 0xe7ac68;

void hit(size_t index, int32_t x, int32_t y, int32_t width, int32_t height) {
    validHit[index] = true;
    hits[index] = redraw::area(x, y, width, height);
}

int32_t textWidth(const char *text, const lv_font_t *font) {
    lv_point_t size;
    lv_text_get_size(&size, text, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return size.x;
}

bool gear(lv_obj_t *button, int32_t width, int32_t height) {
    const uint32_t gray = 0xa9abae;
    const int32_t x = width / 2, y = height / 2;
    const int32_t offsets[][2] = {{0, -6},  {0, 6},  {-6, 0}, {6, 0},
                                  {-4, -4}, {4, -4}, {-4, 4}, {4, 4}};
    for (const auto &offset : offsets) {
        if (!box(button, x + px(offset[0] - 2), y + px(offset[1] - 2), px(4), px(4), gray,
                 LV_OPA_COVER, px(1))) {
            return false;
        }
    }
    lv_obj_t *ring =
        box(button, x - px(6), y - px(6), px(12), px(12), 0, LV_OPA_TRANSP, LV_RADIUS_CIRCLE);
    if (!ring) {
        return false;
    }
    lv_obj_set_style_border_width(ring, px(3), 0);
    lv_obj_set_style_border_color(ring, lv_color_hex(gray), 0);
    lv_obj_set_style_border_opa(ring, LV_OPA_COVER, 0);
    return true;
}

bool tileContent(lv_obj_t *tile, const Palette &colors, const UiView &v, const UiFonts &fonts,
                 size_t index, int32_t width, int32_t height) {
    const int32_t art = px(36), inset = px(6), gap = px(4);
    const int32_t line = lv_font_get_line_height(fonts.item);
    const int32_t top = (height - art - gap - line) / 2;
    const int32_t left = (width - art) / 2;
    const lv_image_dsc_t *icon = appIconImage(v.appIcons[index], density() == 2);
    if (icon) {
        lv_obj_t *image = lv_image_create(tile);
        if (!image) {
            return false;
        }
        lv_image_set_src(image, icon);
        lv_obj_set_pos(image, left, top);
    } else {
        const char first = v.items[index][0]; // app ids are ASCII
        const char upper =
            first >= 'a' && first <= 'z' ? static_cast<char>(first - 'a' + 'A') : first;
        const char initial[] = {upper, 0};
        lv_obj_t *fallback = box(tile, left, top, art, art, 0x353c48, LV_OPA_COVER, px(5));
        lv_obj_t *mark = fallback ? label(fallback, initial, fonts.item, colors.foreground, 0,
                                          (art - line) / 2, art)
                                  : NULL;
        if (!mark) {
            return false;
        }
        lv_obj_set_style_text_align(mark, LV_TEXT_ALIGN_CENTER, 0);
    }
    const int32_t room = width - 2 * inset;
    const int32_t labelWidth = textWidth(v.items[index], fonts.item);
    if (index == v.focus) {
        nameOverflows = labelWidth > room;
    }
    lv_obj_t *clip = box(tile, inset, top + art + gap, room, line, 0, LV_OPA_TRANSP, 0);
    if (!clip) {
        return false;
    }
    lv_obj_set_scrollable(clip, false);
    const bool scroll = index == v.focus && labelWidth > room;
    const int32_t offset =
        scroll ? (labelWidth - room) * static_cast<int32_t>(v.appNameTick) / 40 : 0;
    lv_obj_t *name = label(clip, v.items[index], fonts.item, colors.foreground, -offset, 0,
                           scroll ? labelWidth + 1 : room);
    if (!name) {
        return false;
    }
    if (labelWidth <= room) {
        lv_obj_set_style_text_align(name, LV_TEXT_ALIGN_CENTER, 0);
    }
    return true;
}

} // namespace

void resetAppHits() {
    memset(validHit, 0, sizeof(validHit));
    nameOverflows = false;
}

int appItemAt(int x, int y) {
    for (size_t i = 0; i < kItems; ++i) {
        const lv_area_t &a = hits[i];
        if (validHit[i] && x >= a.x1 && x <= a.x2 && y >= a.y1 && y <= a.y2) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

void appNameTime(UiView &view, uint64_t now) {
    if (!view.appGrid || view.focus >= view.appTiles || view.modal.shown) {
        lastName[0] = 0;
        return;
    }
    if (strcmp(lastName, view.items[view.focus])) {
        strcpy(lastName, view.items[view.focus]);
        focusMs = now;
    } else if (nameOverflows && now >= focusMs) {
        const unsigned step = static_cast<unsigned>(((now - focusMs) / 60) % 100);
        view.appNameTick = step <= 14 || step >= 95 ? 0
                           : step <= 54             ? step - 14
                           : step <= 74             ? 40
                                                    : (95 - step) * 40 / 21;
    }
}

lv_obj_t *activeApp(const Palette &colors, lv_obj_t *parent, int32_t x, int32_t y, int32_t width,
                    int32_t height, bool focus, bool moving) {
    lv_obj_t *body = box(parent, x, y, width, height, moving ? kMoving : kActive, LV_OPA_COVER,
                         corner(colors, height));
    if (body && focus) {
        lv_obj_set_style_outline_width(body, px(1), 0);
        lv_obj_set_style_outline_pad(body, -px(1), 0);
        lv_obj_set_style_outline_color(body, lv_color_hex(moving ? kMoveEdge : colors.accent), 0);
        lv_obj_set_style_outline_opa(body, LV_OPA_COVER, 0);
    }
    return body;
}

int32_t appMenuHeader(lv_obj_t *screen, const Palette &colors, const UiView &v,
                      const lv_font_t *font, int32_t right, int32_t top) {
    const size_t setting = v.itemCount - 2, toggle = v.itemCount - 1;
    const int32_t height = lv_font_get_line_height(font) + px(6), side = height + px(2);
    const int32_t cogX = right - side, y = top + px(1);
    lv_obj_t *cog = row(colors, screen, cogX, y, side, height, v.focus == setting, false);
    if (!cog || !gear(cog, side, height)) {
        return -1;
    }
    hit(setting, cogX, y, side, height);
    int32_t x = cogX - px(5);
    for (int i = 1; i >= 0; --i) {
        const bool current = i ? !v.appGrid : v.appGrid;
        const char *name = text(i ? T_APP_LIST : T_APP_ICONS);
        const int32_t width = textWidth(name, font) + px(12);
        x -= width;
        lv_obj_t *part =
            row(colors, screen, x, y, width, height, !current && v.focus == toggle, false);
        lv_obj_t *caption =
            part ? label(part, name, font, current ? colors.foreground : colors.muted, px(6), px(3),
                         width - px(10))
                 : NULL;
        if (!caption || (current && !box(part, 0, height - px(1), width, px(1), colors.accent,
                                         LV_OPA_COVER, 0))) {
            return -1;
        }
        if (!current) {
            hit(toggle, x, y, width, height);
        }
    }
    return right - x + px(6);
}

int appGrid(lv_obj_t *screen, const Palette &colors, const UiView &v, const UiFonts &fonts,
            int32_t right, int32_t top, int32_t bottom, redraw::Drawn &drawn) {
    if (!v.appTiles) {
        return 0;
    }
    const int32_t left = gutter(colors), gap = px(2);
    const size_t columns = appColumns(v.appTiles);
    const size_t rows = (v.appTiles + columns - 1) / columns, visible = rows < 2 ? rows : 2;
    if (v.appTiles != lastCount || firstRow + visible > rows) {
        firstRow = 0;
    }
    lastCount = v.appTiles;
    if (v.focus < v.appTiles) {
        const size_t focusRow = v.focus / columns;
        if (focusRow < firstRow) {
            firstRow = focusRow;
        } else if (focusRow >= firstRow + visible) {
            firstRow = focusRow - visible + 1;
        }
    }
    const int32_t rowCount = static_cast<int32_t>(visible),
                  colCount = static_cast<int32_t>(columns);
    const int32_t height = bottom - top, width = right - left;
    if (height < px(46) * rowCount || width <= gap * colCount) {
        return 0;
    }
    const int32_t bar = visible < rows ? px(4) : 0;
    const int32_t usableWidth = width + gap - (bar ? bar + px(4) : 0);
    const int32_t usableHeight = height + gap;
    drawn.list = redraw::area(left, top, width, height);
    drawn.scroll = static_cast<int32_t>(firstRow);
    drawn.rows = v.appTiles;
    for (size_t i = 0; i < v.appTiles; ++i) {
        drawn.row[i].area = redraw::none();
    }
    if (bar) {
        const int32_t totalRows = static_cast<int32_t>(rows);
        const int32_t x = right - bar;
        const int32_t y = top + height * static_cast<int32_t>(firstRow) / totalRows;
        if (!box(screen, x, top, bar, height, colors.track, LV_OPA_COVER, corner(colors, bar)) ||
            !box(screen, x, y, bar, height * rowCount / totalRows, colors.muted, LV_OPA_COVER,
                 corner(colors, bar))) {
            return -1;
        }
    }
    for (size_t slot = 0; slot < visible * columns; ++slot) {
        const size_t index = slot + firstRow * columns;
        const int32_t col = static_cast<int32_t>(slot % columns);
        const int32_t rowIndex = static_cast<int32_t>(slot / columns);
        const int32_t x = left + usableWidth * col / colCount;
        const int32_t y = top + usableHeight * rowIndex / rowCount;
        const int32_t w = left + usableWidth * (col + 1) / colCount - x - gap;
        const int32_t h = top + usableHeight * (rowIndex + 1) / rowCount - y - gap;
        const bool present = index < v.appTiles, focus = present && index == v.focus;
        const bool moving = focus && v.appPicked, active = present && v.appActive[index];
        lv_obj_t *tile =
            active || moving ? activeApp(colors, screen, x, y, w, h, focus, moving)
            : focus          ? row(colors, screen, x, y, w, h, true, false)
                    : box(screen, x, y, w, h, colors.panel, LV_OPA_COVER, corner(colors, h));
        if (!tile) {
            return -1;
        }
        lv_obj_set_scrollable(tile, false);
        if (present) {
            if (!tileContent(tile, colors, v, fonts, index, w, h)) {
                return -1;
            }
            hit(index, x, y, w, h);
            redraw::setAppTile(drawn, v, index, x, y, w, h);
        }
    }
    return 0;
}

} // namespace draw
} // namespace gui
} // namespace nbt
