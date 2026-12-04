// SPDX-License-Identifier: MPL-2.0
/* The renderer's LVGL display on a frame (ui_renderer.cpp), and what it drew
 * there, so that the next render redraws only what changed: `layout` digests
 * all that moves things or reaches across the frame (its size, the theme, the
 * fonts, the code, the dialog, the QR code, how many lines and items); the
 * regions digest the rest. Same layout: only the regions whose digest
 * changed are invalidated. */
#ifndef NBT_GUI_UI_REDRAW_HPP
#define NBT_GUI_UI_REDRAW_HPP

#include "lvgl/lvgl.h"
#include "nbt/gui/frame.hpp"
#include "nbt/gui/qr_code.hpp"
#include "nbt/gui/ui_fonts.hpp"
#include "nbt/gui/ui_view.hpp"

#include <stddef.h>
#include <stdint.h>

namespace nbt {
namespace gui {
namespace redraw {

/* A part of the frame and a digest of what it shows. */
struct Region {
    lv_area_t area; // empty when x2 < x1
    uint32_t key;
};

struct Drawn {
    bool valid;
    uint32_t layout;
    Region header; // the title and the busy mark
    Region lines;
    Region bar;
    lv_area_t list; // the list's box: its rows and scroll bar
    int32_t scroll;
    size_t rows;
    Region row[kItems]; // each item's row where it is on the frame, scrolled
};

/* LVGL's display, drawing straight into this frame's pixels (direct mode),
 * the same as last time unless the frame is another one (a window opened
 * again, a test's): then `whole` is set. NULL when LVGL cannot draw there. */
lv_display_t *bind(Frame &frame, bool &whole);
/* Draws what is invalidated; `drawn` covers it. */
void refresh(lv_display_t *display, Area &drawn);

/* x, y, w x h; nothing when w or h is 0. */
lv_area_t area(int32_t x, int32_t y, int32_t w, int32_t h);
lv_area_t none();

uint32_t layoutKey(const UiView &v, const Frame &frame, const UiFonts &fonts, const QrCode *qr,
                   size_t qx, size_t qy, size_t qrScale);
uint32_t headerKey(const UiView &v);
uint32_t linesKey(const UiView &v);
uint32_t barKey(const UiView &v);

/* The list at (0, y), `width` wide, `rows` rows of `rowHeight` shown,
 * scrolled by `scroll`: its box and each item's row in `d`. */
void setList(Drawn &d, const UiView &v, int32_t y, int32_t width, int32_t rowHeight, size_t rows,
             int32_t scroll);
void setAppTile(Drawn &d, const UiView &v, size_t i, int32_t x, int32_t y, int32_t w, int32_t h);

/* Invalidates on `screen` what differs from `last` to `next`: all of it when
 * `whole`, `last` is not valid or the layout changed. */
void invalidate(lv_obj_t *screen, const Drawn &last, const Drawn &next, bool whole);

} // namespace redraw
} // namespace gui
} // namespace nbt

#endif
