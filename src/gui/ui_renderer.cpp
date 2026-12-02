// SPDX-License-Identifier: MPL-2.0
/* Renders the GUI view model with LVGL into a Frame. LVGL draws straight into
 * the frame's pixels (direct mode), which keep the last view: each render
 * builds the object tree again with invalidation off, then invalidates only
 * what changed (ui_redraw.hpp), so moving the focus redraws a few rows
 * instead of the panel (1440x540 on a car). */
#include "nbt/gui/ui_renderer.hpp"

#include "lvgl/lvgl.h"
#include "nbt/gui/text.hpp"
#include "nbt/gui/ui_draw.hpp"
#include "nbt/gui/ui_fonts.hpp"
#include "nbt/gui/ui_redraw.hpp"

#include <errno.h>
#include <string.h>

namespace nbt {
namespace gui {
namespace {

const Palette *colors; // the view's theme in pixels, set by render()
Palette scaled;
const int32_t kScrollbarWidth = 6, kScrollbarGap = 6;
using draw::box;
using draw::kBarHeight;
using draw::kMargin;
using draw::label;
using draw::px;
const size_t kMaxSide = 4096u;

using redraw::area;
using redraw::Drawn;

lv_display_t *display;
bool forget = true; // draw the whole frame next time
Drawn last, next;
int32_t listScroll;
size_t listCount, listRows;
char listTitle[kTextMax + 1];
// Where the last frame drew its list, for touches (UiRenderer::itemAt).
int32_t hitTop, hitRow, hitHeight, hitRight;

int renderList(lv_obj_t *screen, const UiView *v, const lv_font_t *itemFont, int32_t textRight,
               int32_t y, size_t frameHeight) {
    const int32_t rowHeight = lv_font_get_line_height(itemFont) + px(8);
    const int32_t margin = px(kMargin), bar = px(kScrollbarWidth), barGap = px(kScrollbarGap);
    size_t rows = y < static_cast<int32_t>(frameHeight)
                      ? (frameHeight - static_cast<size_t>(y)) / static_cast<size_t>(rowHeight)
                      : 0;
    rows = rows > v->itemCount ? v->itemCount : rows;
    if (!rows || textRight <= margin / 2 + 2 * margin + bar + barGap) {
        return 0;
    }
    const bool overflow = rows < v->itemCount;
    const int32_t gutter = draw::gutter(*colors); // left of the rows: the focused one's mark
    const int32_t listWidth = textRight;
    const int32_t rowWidth = listWidth - gutter - (overflow ? bar + barGap : 0);
    const int32_t listHeight = static_cast<int32_t>(rows) * rowHeight;
    lv_obj_t *focused = NULL;
    if (overflow && !box(screen, textRight - bar, y, bar, listHeight, colors->track, LV_OPA_COVER,
                         draw::corner(*colors, bar))) {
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
    lv_obj_set_style_bg_color(list, lv_color_hex(colors->muted), LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_opa(list, LV_OPA_COVER, LV_PART_SCROLLBAR);
    lv_obj_set_style_radius(list, draw::corner(*colors, bar), LV_PART_SCROLLBAR);
    for (size_t i = 0; i < v->itemCount; ++i) {
        const bool isAction = v->itemStyle[i] == ItemAction;
        const bool isFocus = i == v->focus;
        lv_obj_t *row = box(list, 0, static_cast<int32_t>(i) * rowHeight, gutter + rowWidth,
                            rowHeight, 0, LV_OPA_TRANSP, 0);
        lv_obj_t *body =
            row ? draw::row(*colors, row, gutter, 0, rowWidth, rowHeight - px(2), isFocus, isAction)
                : NULL;
        if (!body || (isFocus ? draw::mark(*colors, row, body, rowWidth, rowHeight - px(2))
                              : (i + 1 != v->focus &&
                                 draw::rule(*colors, row, gutter + margin / 2, rowHeight - px(1),
                                            rowWidth - margin, true)))) {
            return -1;
        }
        lv_obj_set_scrollable(row, false);
        if (isFocus) {
            focused = row;
        }
        label(body, v->items[i], itemFont,
              (!isFocus && isAction) ? colors->action : colors->foreground, draw::inset(*colors),
              px(3), rowWidth - margin / 2 - 2 * draw::inset(*colors));
    }
    lv_obj_update_layout(list);
    if (overflow && !strcmp(listTitle, v->title) && listCount == v->itemCount && listRows == rows) {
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
    listCount = v->itemCount;
    listRows = rows;
    redraw::setList(next, *v, y, listWidth, rowHeight, rows, listScroll);
    return 0;
}

/* A wait's lines and spinner, centred below the header (top `y`): where the
 * page goes on, or -1. */
int32_t renderSpinner(lv_obj_t *screen, const UiView *v, const lv_font_t *font, int32_t textRight,
                      int32_t y, int32_t frameHeight) {
    const int32_t margin = px(kMargin), lineHeight = lv_font_get_line_height(font) + px(4);
    const int32_t size = px(56), gap = px(20);
    const int32_t linesHeight = static_cast<int32_t>(v->lineCount) * lineHeight;
    const int32_t room = frameHeight - y - linesHeight - gap - size;
    int32_t top = y + (room > 0 ? room / 2 : 0);
    next.lines.area = area(margin, top, textRight - margin, linesHeight);
    for (size_t i = 0; i < v->lineCount; ++i, top += lineHeight) {
        lv_obj_t *line =
            label(screen, v->lines[i], font, colors->foreground, margin, top, textRight - margin);
        if (!line) {
            return -1;
        }
        lv_obj_set_style_text_align(line, LV_TEXT_ALIGN_CENTER, 0);
    }
    const int32_t cx = (margin + textRight) / 2, cy = top + gap + size / 2;
    if (draw::spinner(*colors, screen, cx, cy, size, v->spinAngle)) {
        return -1;
    }
    next.bar.area = area(cx - size / 2, cy - size / 2, size, size);
    next.bar.key = redraw::barKey(*v);
    return cy + size / 2 + px(6);
}

} // namespace

void UiRenderer::invalidate() {
    forget = true;
}

int UiRenderer::itemAt(int x, int y) {
    if (hitRow <= 0 || x < 0 || x >= hitRight || y < hitTop || y >= hitTop + hitHeight) {
        return -1;
    }
    const int32_t item = (y - hitTop + listScroll) / hitRow;
    return item >= 0 && static_cast<size_t>(item) < listCount ? static_cast<int>(item) : -1;
}

int UiRenderer::rowHeight() {
    return hitRow > 0 ? static_cast<int>(hitRow) : static_cast<int>(px(30));
}

core::Status UiRenderer::render(const UiView &viewRef, const QrCode *qr, Frame &frameRef,
                                Area *changed) {
    const UiView *v = &viewRef;
    hitRow = 0; // no list in this frame until one is drawn
    Frame *frame = &frameRef;
    size_t qrScale = 0, qx = 0, qy = 0;
    if (changed) {
        *changed = Area();
    }
    if (!v || !frame->valid() || frame->width > kMaxSide || frame->height > kMaxSide ||
        !v->valid() || (qr && (!qr->size() || qr->size() > kQrMaxSize)) ||
        !(display = redraw::bind(*frame, forget))) {
        return core::Status::error(EINVAL, "cannot render UI");
    }
    // A car's panel at its full size: every size twice, fonts drawn for it.
    draw::setDensity(draw::densityFor(frame->width, frame->height));
    const UiFonts fonts = uiFonts(currentLanguage(), draw::density());
    scaled = palette(v->theme);
    scaled.radius = scaled.radius < 0 ? scaled.radius : px(scaled.radius);
    scaled.edge = px(scaled.edge);
    scaled.underline = px(scaled.underline);
    colors = &scaled;
    const lv_font_t *titleFont = fonts.title, *lineFont = fonts.line, *itemFont = fonts.item;
    const int32_t margin = px(kMargin);
    int32_t textRight = static_cast<int32_t>(frame->width) - margin;
    if (qr) {
        const size_t side = qr->size() + 2 * kQrQuiet;
        const size_t maxScale = frame->width / 2 / side;
        qrScale = frame->height / side < maxScale ? frame->height / side : maxScale;
        if (qrScale >= 2) {
            qx = frame->width - side * qrScale - static_cast<size_t>(margin / 2);
            qy = (frame->height - side * qrScale) / 2;
            textRight = static_cast<int32_t>(qx) - margin / 2;
        } else {
            qrScale = 0;
        }
    }
    next = Drawn();
    next.valid = true;
    next.layout = redraw::layoutKey(*v, *frame, fonts, qr, qx, qy, qrScale);
    next.header.area = next.lines.area = next.bar.area = next.list = redraw::none();
    lv_obj_t *screen = lv_display_get_screen_active(display);
    // The tree is built anew; what it draws differently is invalidated after.
    struct Invalidation { // off while building, back on for any return
        bool off;
        Invalidation() : off(true) {
            lv_display_enable_invalidation(display, false);
        }
        ~Invalidation() {
            on();
        }
        void on() {
            if (off) {
                lv_display_enable_invalidation(display, true);
                off = false;
            }
        }
    } invalidation;
    lv_obj_clean(screen);
    lv_obj_set_scrollable(screen, false);
    const int32_t top = px(10);
    int32_t y = top + lv_font_get_line_height(titleFont) + px(6);
    const int32_t titleX = margin + draw::titleInset(*colors);
    if (draw::backdrop(*colors, screen, static_cast<int32_t>(frame->width),
                       static_cast<int32_t>(frame->height), y - px(4)) ||
        draw::rule(*colors, screen, margin, y - px(4), textRight - margin, false)) {
        forget = true;
        return core::Status::error(EINVAL, "cannot render UI");
    }
    label(screen, v->title, titleFont, colors->foreground, titleX, top,
          textRight - titleX - (v->busy ? px(40) : 0));
    if (v->busy) {
        label(screen, "...", titleFont, colors->muted, textRight - px(32), top, px(32));
    }
    next.header.area = area(titleX, top, textRight - titleX, lv_font_get_line_height(titleFont));
    next.header.key = redraw::headerKey(*v);
    if (v->spinner) { // the lines centred in the title's font, the spinner under them
        y = renderSpinner(screen, v, titleFont, textRight, y, static_cast<int32_t>(frame->height));
        if (y < 0) {
            forget = true;
            return core::Status::error(EINVAL, "cannot render UI");
        }
    }
    const int32_t lineHeight = lv_font_get_line_height(lineFont) + px(2);
    if (!v->spinner) {
        next.lines.area =
            area(margin, y, textRight - margin, static_cast<int32_t>(v->lineCount) * lineHeight);
    }
    next.lines.key = redraw::linesKey(*v);
    for (size_t i = 0; i < v->lineCount && !v->spinner; ++i, y += lineHeight) {
        label(screen, v->lines[i], lineFont, colors->muted, margin, y, textRight - margin);
    }
    if (v->code[0]) { // the pairing code, large on a highlighted panel, as on the phone
        const lv_font_t *codeFont = fonts.code;
        const int32_t panelHeight = lv_font_get_line_height(codeFont) + px(16);
        lv_obj_t *panel = draw::row(*colors, screen, margin, y + px(6), textRight - margin,
                                    panelHeight, true, false);
        lv_obj_t *digits = panel ? label(panel, v->code, codeFont, colors->foreground, 0, px(8),
                                         textRight - 2 * margin)
                                 : NULL;
        if (!digits) {
            forget = true;
            return core::Status::error(EINVAL, "cannot render UI");
        }
        lv_obj_set_style_text_align(digits, LV_TEXT_ALIGN_CENTER, 0);
        y += panelHeight + px(12);
    }
    if (v->progress >= 0 && textRight > margin) {
        const int32_t barTop = y + px(2);
        int32_t barBottom = barTop + px(kBarHeight);
        y += px(kBarHeight) + px(6);
        const int32_t stepY = y + px(6); // the install's step under way, under the whole install
        if (draw::bar(*colors, screen, margin, barTop, textRight - margin, v->progress) ||
            (v->stepLabel[0] && (!label(screen, v->stepLabel, lineFont, colors->muted, margin,
                                        stepY, textRight - margin) ||
                                 draw::bar(*colors, screen, margin, stepY + lineHeight,
                                           textRight - margin, v->stepProgress)))) {
            forget = true;
            return core::Status::error(EINVAL, "cannot render UI");
        }
        if (v->stepLabel[0]) {
            barBottom = stepY + lineHeight + px(kBarHeight);
            y = barBottom + px(6);
        }
        next.bar.area = area(margin, barTop, textRight - margin, barBottom - barTop);
        next.bar.key = redraw::barKey(*v);
    }
    if (v->itemCount && renderList(screen, v, itemFont, textRight, y + px(6), frame->height)) {
        forget = true;
        return core::Status::error(EINVAL, "cannot render UI");
    }
    if (v->modal.shown &&
        draw::dialog(*colors, screen, &v->modal, titleFont, lineFont, itemFont,
                     static_cast<int32_t>(frame->width), static_cast<int32_t>(frame->height))) {
        forget = true;
        return core::Status::error(EINVAL, "cannot render UI");
    }
    lv_obj_update_layout(screen); // positions settle before invalidation is back on
    invalidation.on();
    redraw::invalidate(screen, last, next, forget);
    Area drawn = Area();
    redraw::refresh(display, drawn);
    last = next;
    const bool whole = forget;
    forget = false;
    if (qrScale) { // drawn over LVGL's pixels: again wherever LVGL drew
        const size_t side = (qr->size() + 2 * kQrQuiet) * qrScale;
        const Area code = {qx, qy, side, side};
        if (whole || (!drawn.empty() && drawn.x < qx + side && qx < drawn.x + drawn.width &&
                      drawn.y < qy + side && qy < drawn.y + drawn.height)) {
            const core::Status status = qr->render(*frame, qx, qy, qrScale);
            if (!status.ok()) {
                forget = true;
                return status;
            }
            drawn.add(code);
        }
    }
    if (changed) {
        *changed = drawn;
    }
    return core::Status();
}

} // namespace gui
} // namespace nbt
