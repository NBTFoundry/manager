// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_SELFTEST_VIEW_HPP
#define NBT_SELFTEST_VIEW_HPP

// What the self test application shows and plays: its screen (the SDK's UI
// kit, in the manager's look and language), its phone page and its tone
// (main.cpp has the phases).

#include "probes.hpp"
#include "report.hpp"

#include "nbt/app/companion.hpp"
#include "nbt/ui/page.hpp"
#include "nbt/ui/renderer.hpp"
#include "nbt/ui/window.hpp"

#include <stdint.h>

namespace selftest {

enum Phase { kBars, kTurn, kPush, kTouch, kSwipe, kFinish, kDone };

// One rising tone, 400 to 1600 Hz in 3 s, from half a second in: a break or a
// skip in the sound is heard as a click or a jump in it.
struct Sweep {
    unsigned rate;
    uint64_t sample;
    uint32_t phase; // of the wave, a full turn = 2^32
};
/* An AudioPcm render callback; `context` is a Sweep. */
void sweep(void *context, int16_t *out, int frames);

/* The screen: the colour bars, the touch target and the finger over them, the
 * prompt above. While the bars are asked about, a line crosses them: each of
 * its steps is a frame drawn and shown, which the `screen` check counts. */
class Screen {
public:
    Screen();
    /* `page` for `phase`; `crossing` where the line crossing the bars is, in
     * thousandths of their width (-1: none); `diagStep` non-zero: the
     * diagnostics request being asked (native program). */
    void fill(nbt::ui::Page &page, Phase phase, int crossing, const TouchProbe &touch,
              const Report &report, unsigned diagStep);

private:
    Screen(const Screen &);
    Screen &operator=(const Screen &);
    static int draw(void *context, const nbt::ui::DrawContext &where);
    nbt::ui::Custom custom_;
    Phase phase_;
    int crossing_, x_, y_;
    bool finger_;
    char line_[nbt::ui::kTextMax + 1];
};

/* Each screen once, off screen (a health check, so the check covers them):
 * their digests in the log, "page <name> <digest>". */
void drawScreens(nbt::ui::Window &window);

// The button's id: the phone app presses it after "Take part in the test"
// in its Self test panel (its src/car/selfTest.ts): the way back is checked.
extern const char kPhoneButton[];
/* The phone page: what the driver is asked, the progress, and the button
 * until the phone pressed it (`answered`). */
void showPage(nbt::app::Companion &page, Phase phase, unsigned percent, bool answered);

} // namespace selftest

#endif
