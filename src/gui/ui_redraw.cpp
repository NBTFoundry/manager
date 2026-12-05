// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/ui_redraw.hpp"

#include "nbt/gui/text.hpp"
#include "nbt/gui/ui_draw.hpp"
#include "nbt/util.h"

#include <stdint.h>
#include <string.h>

namespace nbt {
namespace gui {
namespace redraw {
namespace {

const uint32_t kSeed = 2166136261u;

lv_display_t *display;
unsigned char *boundPixels; // the frame the display draws into
size_t boundWidth, boundHeight, boundStride;
Area *flushed; // during refresh(): what LVGL drew
int initialized;

uint32_t tick() {
    uint64_t ms = 0;
    return nbt_monotonic_ms(&ms) ? 0 : static_cast<uint32_t>(ms);
}

void flush(lv_display_t *d, const lv_area_t *a, uint8_t *pixels) {
    (void)pixels; // direct mode: drawn in place, in frame coordinates
    if (flushed && a->x1 >= 0 && a->y1 >= 0 && a->x2 >= a->x1 && a->y2 >= a->y1) {
        Area drawn = {static_cast<size_t>(a->x1), static_cast<size_t>(a->y1),
                      static_cast<size_t>(a->x2 - a->x1 + 1),
                      static_cast<size_t>(a->y2 - a->y1 + 1)};
        flushed->add(drawn);
    }
    lv_display_flush_ready(d);
}

// FNV-1a.
uint32_t hashBytes(uint32_t h, const void *data, size_t size) {
    const unsigned char *p = static_cast<const unsigned char *>(data);
    for (size_t i = 0; i < size; ++i) {
        h = (h ^ p[i]) * 16777619u;
    }
    return h;
}

uint32_t hashText(uint32_t h, const char *text) {
    return hashBytes(h, text, strlen(text) + 1);
}

template <class T> uint32_t hashValue(uint32_t h, const T &value) {
    return hashBytes(h, &value, sizeof(value));
}

bool sameArea(const lv_area_t &a, const lv_area_t &b) {
    return a.x1 == b.x1 && a.y1 == b.y1 && a.x2 == b.x2 && a.y2 == b.y2;
}

bool clip(lv_area_t &a, const lv_area_t &to) {
    a.x1 = a.x1 > to.x1 ? a.x1 : to.x1;
    a.y1 = a.y1 > to.y1 ? a.y1 : to.y1;
    a.x2 = a.x2 < to.x2 ? a.x2 : to.x2;
    a.y2 = a.y2 < to.y2 ? a.y2 : to.y2;
    return a.x1 <= a.x2 && a.y1 <= a.y2;
}

void redrawArea(lv_obj_t *screen, const lv_area_t &a) {
    if (a.x1 <= a.x2 && a.y1 <= a.y2) {
        (void)lv_obj_invalidate_area(screen, &a);
    }
}

void redrawRegion(lv_obj_t *screen, const Region &was, const Region &now) {
    if (was.key != now.key || !sameArea(was.area, now.area)) {
        redrawArea(screen, was.area);
        redrawArea(screen, now.area);
    }
}

uint32_t rowKey(const UiView &v, size_t i) {
    uint32_t h = hashText(kSeed, v.items[i]);
    h = hashValue(h, v.itemStyle[i]);
    h = hashValue(h, static_cast<unsigned char>(i == v.focus));
    h = hashValue(h, static_cast<unsigned char>(i + 1 == v.focus)); // its rule hidden
    if (v.appViewSelector && i < v.appTiles) {
        h = hashValue(h, v.appActive[i]);
        h = hashValue(h, v.appIcons[i]);
        if (i == v.focus) {
            h = hashValue(h, v.appPicked);
            h = hashValue(h, v.appNameTick);
        }
    }
    return h;
}

} // namespace

lv_display_t *bind(Frame &frame, bool &whole) {
    if (!initialized) {
        lv_init();
        lv_tick_set_cb(tick);
        initialized = 1;
    }
    if (display && boundPixels == frame.pixels && boundWidth == frame.width &&
        boundHeight == frame.height && boundStride == frame.stride) {
        return display;
    }
    if (display) {
        lv_display_delete(display);
        display = NULL;
    }
    boundPixels = NULL;
    whole = true;
    // Direct mode wants the buffer aligned (LV_DRAW_BUF_ALIGN) and whole:
    // Frame::valid() checked its size.
    if (reinterpret_cast<uintptr_t>(frame.pixels) % 4u || frame.stride % 4u ||
        frame.stride > UINT32_MAX / frame.height) {
        return NULL;
    }
    display =
        lv_display_create(static_cast<int32_t>(frame.width), static_cast<int32_t>(frame.height));
    if (!display) {
        return NULL;
    }
    lv_display_set_color_format(display, LV_COLOR_FORMAT_XRGB8888);
    lv_display_set_buffers_with_stride(
        display, frame.pixels, NULL, static_cast<uint32_t>(frame.stride * frame.height),
        static_cast<uint32_t>(frame.stride), LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(display, flush);
    boundPixels = frame.pixels;
    boundWidth = frame.width;
    boundHeight = frame.height;
    boundStride = frame.stride;
    return display;
}

void refresh(lv_display_t *d, Area &drawn) {
    drawn = Area();
    flushed = &drawn;
    lv_refr_now(d);
    flushed = NULL;
}

lv_area_t area(int32_t x, int32_t y, int32_t w, int32_t h) {
    lv_area_t a;
    a.x1 = x;
    a.y1 = y;
    a.x2 = x + w - 1;
    a.y2 = y + h - 1;
    return a;
}

lv_area_t none() {
    return area(0, 0, 0, 0);
}

uint32_t layoutKey(const UiView &v, const Frame &frame, const UiFonts &fonts, const QrCode *qr,
                   size_t qx, size_t qy, size_t qrScale) {
    uint32_t h = hashValue(kSeed, frame.pixels);
    h = hashValue(h, frame.width);
    h = hashValue(h, frame.height);
    h = hashValue(h, frame.stride);
    h = hashValue(h, draw::density());
    h = hashValue(h, v.theme);
    h = hashValue(h, fonts.title);
    h = hashValue(h, fonts.line);
    h = hashValue(h, fonts.item);
    h = hashValue(h, fonts.code);
    h = hashValue(h, v.lineCount);
    h = hashText(h, v.code);
    h = hashValue(h, static_cast<unsigned char>(v.progress >= 0));
    h = hashValue(h, static_cast<unsigned char>(v.stepLabel[0] != 0));
    h = hashValue(h, v.spinner);
    h = hashValue(h, v.itemCount);
    h = hashValue(h, v.appViewSelector);
    h = hashValue(h, v.appGrid);
    h = hashValue(h, v.installCard);
    h = hashValue(h, v.modal.shown);
    if (v.modal.shown) {
        h = hashText(h, v.modal.title);
        h = hashText(h, v.modal.text);
        h = hashValue(h, v.modal.progress);
        h = hashValue(h, v.modal.itemCount);
        h = hashValue(h, v.modal.focus);
        for (size_t i = 0; i < v.modal.itemCount && i < kModalItems; ++i) {
            h = hashText(h, v.modal.items[i]);
        }
    }
    h = hashValue(h, qrScale);
    if (qr && qrScale) {
        h = hashValue(h, qx);
        h = hashValue(h, qy);
        h = hashValue(h, qr->size());
        for (unsigned y = 0; y < qr->size(); ++y) {
            for (unsigned x = 0; x < qr->size(); ++x) {
                h = hashValue(h, static_cast<unsigned char>(qr->dark(x, y)));
            }
        }
    }
    return h;
}

uint32_t headerKey(const UiView &v) {
    uint32_t h = hashText(hashValue(kSeed, v.busy), v.title);
    if (v.appViewSelector) {
        h = hashValue(h, currentLanguage());
        h = hashValue(h, v.focus >= v.appTiles ? v.focus : kItems);
    }
    return h;
}

uint32_t linesKey(const UiView &v) {
    uint32_t h = kSeed;
    for (size_t i = 0; i < v.lineCount; ++i) {
        h = hashText(h, v.lines[i]);
    }
    return hashText(h, v.appControls);
}

uint32_t barKey(const UiView &v) {
    const uint32_t h = hashValue(hashValue(kSeed, v.progress), v.spinAngle);
    return v.stepLabel[0] ? hashText(hashValue(h, v.stepProgress), v.stepLabel) : h;
}

void setList(Drawn &d, const UiView &v, int32_t y, int32_t width, int32_t rowHeight, size_t rows,
             int32_t scroll) {
    // The scroll bar's track is inside the box: it moves with the scroll.
    d.list = area(0, y, width, static_cast<int32_t>(rows) * rowHeight);
    d.scroll = scroll;
    d.rows = v.appViewSelector ? v.appTiles : v.itemCount;
    for (size_t i = 0; i < d.rows; ++i) {
        d.row[i].area = area(0, y + static_cast<int32_t>(i) * rowHeight - scroll, width, rowHeight);
        if (!clip(d.row[i].area, d.list)) {
            d.row[i].area = none();
        }
        d.row[i].key = rowKey(v, i);
    }
}

void setAppTile(Drawn &d, const UiView &v, size_t i, int32_t x, int32_t y, int32_t w, int32_t h) {
    d.row[i].area = area(x, y, w, h);
    d.row[i].key = rowKey(v, i);
}

void invalidate(lv_obj_t *screen, const Drawn &last, const Drawn &next, bool whole) {
    if (whole || !last.valid || last.layout != next.layout) {
        lv_obj_invalidate(screen);
        return;
    }
    redrawRegion(screen, last.header, next.header);
    redrawRegion(screen, last.lines, next.lines);
    redrawRegion(screen, last.bar, next.bar);
    if (last.rows != next.rows || last.scroll != next.scroll || !sameArea(last.list, next.list)) {
        redrawArea(screen, last.list);
        redrawArea(screen, next.list);
        return;
    }
    for (size_t i = 0; i < next.rows; ++i) {
        redrawRegion(screen, last.row[i], next.row[i]);
    }
}

} // namespace redraw
} // namespace gui
} // namespace nbt
