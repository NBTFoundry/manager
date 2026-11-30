// SPDX-License-Identifier: MPL-2.0
#include "view.hpp"

#include <GLES2/gl2.h>
#include <stdio.h>

#ifndef NBT_SELFTEST_FORM
#define NBT_SELFTEST_FORM "native"
#endif

namespace selftest {
namespace {

using nbt::frontend::Overlay;

const uint32_t kWhite = 0xffffffffu, kGrey = 0xb0b8c0ffu;

void centred(Overlay &o, int width, int top, int scale, const char *text, uint32_t rgba) {
    o.text((width - Overlay::text_width(text, scale)) / 2, top, scale, text, rgba);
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

void draw(nbt::app::VideoEgl &video, Overlay &overlay, Phase phase,
          const selftest::TouchProbe &touch, const Report &report, unsigned diagStep) {
    const int w = video.window_width(), h = video.window_height();
    const int scale = Overlay::scale_for(h), glyph = Overlay::kGlyph;
    glViewport(0, 0, w, h);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    overlay.begin(w, h);
    const int top = h / 5, bar = h * 3 / 5;
    overlay.box(0, top, w / 3, bar, 0xd02020ffu);
    overlay.box(w / 3, top, w - 2 * (w / 3), bar, 0x20b040ffu);
    overlay.box(w - w / 3, top, w / 3, bar, 0x2050e0ffu);
    if (phase == kTouch || phase == kSwipe) {
        const int bw = phase == kSwipe ? w * 2 / 3 : w / 3, bh = bar / 2;
        const int bx = (w - bw) / 2, by = top + (bar - bh) / 2;
        const int border = 4 * scale;
        overlay.box(bx, by, bw, bh, kWhite);
        overlay.box(bx + border, by + border, bw - 2 * border, bh - 2 * border,
                    touch.active() ? 0x308040ffu : 0x102818ffu);
        centred(overlay, w, by + (bh - glyph * 2 * scale) / 2, 2 * scale,
                phase == kSwipe ? "SWIPE TO THE RIGHT" : "TAP HERE", kWhite);
        if (touch.active()) {
            const int mark = 6 * scale;
            overlay.box(touch.x() - mark, touch.y() - mark, 2 * mark, 2 * mark, kWhite);
        }
    }
    centred(overlay, w, glyph * scale / 2, 2 * scale, "NBT MANAGER SELF TEST", kWhite);
    char line[64];
    if (phase == kTurn) {
        snprintf(line, sizeof(line), "TURN THE CONTROLLER");
    } else if (phase == kPush) {
        snprintf(line, sizeof(line), "PUSH THE CONTROLLER");
    } else if (phase == kTouch) {
        snprintf(line, sizeof(line), "TAP THE SCREEN (BACK TO SKIP)");
    } else if (phase == kSwipe) {
        snprintf(line, sizeof(line), "SWIPE RIGHT (BACK TO SKIP)");
    } else if (phase == kFinish && diagStep) {
        snprintf(line, sizeof(line), "%s: ASKING THE CAR %u/%u", NBT_SELFTEST_FORM, diagStep,
                 selftest::DiagProbe::steps());
    } else if (phase == kDone) {
        snprintf(line, sizeof(line), "%s: %u OK, %u FAILED", NBT_SELFTEST_FORM,
                 static_cast<unsigned>(report.count(selftest::kPass)),
                 static_cast<unsigned>(report.count(selftest::kFail)));
    } else {
        snprintf(line, sizeof(line), "%s", NBT_SELFTEST_FORM);
    }
    for (char *c = line; *c; ++c) {
        *c = static_cast<char>(*c >= 'a' && *c <= 'z' ? *c - 32 : *c);
    }
    centred(overlay, w, top + bar + glyph * scale / 2, 2 * scale, line,
            phase == kTurn || phase == kPush || phase == kTouch || phase == kSwipe ? kWhite
                                                                                   : kGrey);
    overlay.end();
    video.swap();
}

void showPage(nbt::app::Companion &page, Phase phase, unsigned percent, bool answered) {
    page.begin();
    page.title("NBT Manager self test");
    page.text(phase == kTurn    ? "Turn the iDrive controller."
              : phase == kPush  ? "Push the iDrive controller."
              : phase == kTouch ? "Tap the screen, or press BACK to skip."
              : phase == kSwipe ? "Swipe to the right, or press BACK to skip."
                                : "Checking...");
    page.progress("Self test", percent);
    if (answered) {
        page.text("The phone answered.");
    } else {
        page.button(kPhoneButton, "Answer from the phone");
    }
}

} // namespace selftest
