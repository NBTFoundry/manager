// SPDX-License-Identifier: MPL-2.0
#include "view.hpp"

#include "text.hpp"

#include "nbt/app/log.hpp"
#include "nbt/ui/draw.hpp"
#include "nbt/ui/text.hpp"

#include <stdio.h>
#include <string.h>

#ifndef NBT_SELFTEST_FORM
#define NBT_SELFTEST_FORM "native"
#endif
#ifndef NBT_SELFTEST_INTERACTIVE
#define NBT_SELFTEST_INTERACTIVE 0
#endif

namespace selftest {
namespace {

namespace draw = nbt::ui::draw;
using draw::px;

const uint32_t kRed = 0xd02020, kGreen = 0x20b040, kBlue = 0x2050e0, kWhite = 0xffffff;
const uint32_t kTarget = 0x102818, kTouched = 0x308040;

/* What the drawing shows, digested (Custom::key): FNV-1a. */
uint32_t digest(const int *values, size_t count) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < count; ++i) {
        h = (h ^ static_cast<uint32_t>(values[i])) * 16777619u;
    }
    return h;
}

const char *prompt(Phase phase) {
    switch (phase) {
    case kBars:
        return tr(NBT_SELFTEST_INTERACTIVE ? T_BARS_TONE : T_BARS);
    case kTurn:
        return tr(T_TURN);
    case kPush:
        return tr(T_PUSH);
    case kTouch:
        return tr(T_TAP);
    case kSwipe:
        return tr(T_SWIPE);
    default:
        return tr(T_CHECKING);
    }
}

} // namespace

const char kPhoneButton[] = "selftest-answer";

void sweep(void *context, int16_t *out, int frames) {
    Sweep &s = *static_cast<Sweep *>(context);
    const uint64_t start = s.rate / 2, length = 3ull * s.rate, fade = s.rate / 50;
    for (int i = 0; i < frames; ++i, ++s.sample) {
        int value = 0;
        if (s.sample >= start && s.sample < start + length) {
            const uint64_t at = s.sample - start;
            const uint64_t hz = 400 + 1200 * at / length;
            s.phase += static_cast<uint32_t>((hz << 32) / s.rate);
            const int turn = static_cast<int>(s.phase >> 16);            // 0..65535
            const int wave = turn < 32768 ? turn - 16384 : 49152 - turn; // a triangle
            const uint64_t edge =
                at < length - 1 - at ? at : length - 1 - at; // no click at the ends
            const int gain = edge < fade ? static_cast<int>(edge * 256 / fade) : 256;
            value = wave * 3000 / 16384 * gain / 256;
        }
        out[2 * i] = out[2 * i + 1] = static_cast<int16_t>(value);
    }
}

Screen::Screen() : phase_(kBars), crossing_(-1), x_(0), y_(0), finger_(false) {
    memset(&custom_, 0, sizeof(custom_));
    custom_.draw = &Screen::draw;
    custom_.context = this;
    line_[0] = 0;
}

void Screen::fill(nbt::ui::Page &page, Phase phase, int crossing, const TouchProbe &touch,
                  const Report &report, unsigned diagStep) {
    phase_ = phase;
    crossing_ = crossing;
    const bool target = phase == kTouch || phase == kSwipe;
    finger_ = target && touch.active();
    x_ = finger_ ? touch.x() : 0;
    y_ = finger_ ? touch.y() : 0;
    const int shown[] = {phase_, crossing_, finger_, x_, y_, nbt::ui::language()};
    custom_.key = digest(shown, sizeof(shown) / sizeof(shown[0]));

    char a[16], b[16];
    if (phase == kFinish && diagStep) {
        snprintf(a, sizeof(a), "%u", diagStep);
        snprintf(b, sizeof(b), "%u", DiagProbe::steps());
        nbt::ui::textf(line_, sizeof(line_), tr(T_ASKING), a, b);
    } else if (phase == kDone) {
        snprintf(a, sizeof(a), "%u", static_cast<unsigned>(report.count(kPass)));
        snprintf(b, sizeof(b), "%u", static_cast<unsigned>(report.count(kFail)));
        nbt::ui::textf(line_, sizeof(line_), tr(T_RESULT), a, b);
    } else {
        snprintf(line_, sizeof(line_), "%s", prompt(phase));
    }
    page = nbt::ui::Page();
    page.title = tr(T_TITLE);
    page.add_line(line_);
    page.aside = NBT_SELFTEST_FORM; // muted: the line in the foreground
    page.custom = &custom_;
}

int Screen::draw(void *context, const nbt::ui::DrawContext &where) {
    const Screen &s = *static_cast<const Screen *>(context);
    lv_obj_t *screen = where.screen;
    const int32_t left = where.left, top = where.top;
    const int32_t w = where.right - where.left, h = where.bottom - where.top;
    const int32_t third = w / 3;
    if (!draw::box(screen, left, top, third, h, kRed, LV_OPA_COVER, 0) ||
        !draw::box(screen, left + third, top, w - 2 * third, h, kGreen, LV_OPA_COVER, 0) ||
        !draw::box(screen, left + w - third, top, third, h, kBlue, LV_OPA_COVER, 0)) {
        return -1;
    }
    if (s.crossing_ >= 0) {
        const int32_t x = left + (w - px(3)) * s.crossing_ / 1000;
        if (!draw::box(screen, x, top, px(3), h, kWhite, LV_OPA_COVER, 0)) {
            return -1;
        }
    }
    if (s.phase_ != kTouch && s.phase_ != kSwipe) {
        return 0;
    }
    const int32_t bw = s.phase_ == kSwipe ? w * 2 / 3 : w / 3, bh = h / 2;
    const int32_t bx = left + (w - bw) / 2, by = top + (h - bh) / 2, border = px(2);
    lv_obj_t *edge = draw::box(screen, bx, by, bw, bh, kWhite, LV_OPA_COVER, px(8));
    lv_obj_t *inside = edge ? draw::box(edge, border, border, bw - 2 * border, bh - 2 * border,
                                        s.finger_ ? kTouched : kTarget, LV_OPA_COVER, px(6))
                            : NULL;
    const lv_font_t *font = where.fonts.title;
    const int32_t text_y = (bh - 2 * border - lv_font_get_line_height(font)) / 2;
    lv_obj_t *label = inside
                          ? draw::label(inside, tr(s.phase_ == kSwipe ? T_SWIPE_HERE : T_TAP_HERE),
                                        font, kWhite, 0, text_y, bw - 2 * border)
                          : NULL;
    if (!label) {
        return -1;
    }
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    if (s.finger_) {
        const int32_t mark = px(12);
        if (!draw::box(screen, s.x_ - mark / 2, s.y_ - mark / 2, mark, mark, kWhite, LV_OPA_COVER,
                       LV_RADIUS_CIRCLE)) {
            return -1;
        }
    }
    return 0;
}

void drawScreens(nbt::ui::Window &window) {
    const char *const names[] = {"bars", "turn", "push", "touch", "swipe", "finish", "done"};
    Screen screen;
    TouchProbe touch;
    const nbt::touch::Event finger = {nbt::touch::Down, window.width() / 2,
                                      window.height() * 3 / 5};
    touch.touched(finger, window.width());
    Report report(NBT_SELFTEST_FORM);
    for (int phase = kBars; phase <= kDone; ++phase) {
        nbt::ui::Page page;
        screen.fill(page, static_cast<Phase>(phase), phase == kBars ? 500 : -1, touch, report,
                    phase == kFinish ? 3 : 0);
        window.show(page, 0);
        nbt::app::log_info("page %s %08x", names[phase], window.frame().digest());
    }
}

void showPage(nbt::app::Companion &page, Phase phase, unsigned percent, bool answered) {
    page.begin();
    page.title(tr(T_TITLE));
    page.text(phase == kTurn || phase == kPush || phase == kTouch || phase == kSwipe
                  ? prompt(phase)
                  : tr(T_CHECKING));
    page.progress(tr(T_PROGRESS), percent);
    if (answered) {
        page.text(tr(T_ANSWERED));
    } else {
        page.button(kPhoneButton, tr(T_ANSWER));
    }
}

} // namespace selftest
