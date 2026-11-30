// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_SELFTEST_VIEW_HPP
#define NBT_SELFTEST_VIEW_HPP

// What the self test application shows and plays: its screen, its phone page
// and its tone (main.cpp has the phases).

#include "probes.hpp"
#include "report.hpp"

#include "nbt/app/companion.hpp"
#include "nbt/app/video.hpp"
#include "nbt/frontend/overlay.hpp"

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

/* The colour bars, the prompt of `phase` and the line under them; `diagStep`
 * non-zero: the diagnostics request being asked (native program). */
void draw(nbt::app::VideoEgl &video, nbt::frontend::Overlay &overlay, Phase phase,
          const TouchProbe &touch, const Report &report, unsigned diagStep);

// The button's id: the phone app presses it after "Take part in the test"
// in its Self test panel (its src/car/selfTest.ts): the way back is checked.
extern const char kPhoneButton[];
/* The phone page: what the driver is asked, the progress, and the button
 * until the phone pressed it (`answered`). */
void showPage(nbt::app::Companion &page, Phase phase, unsigned percent, bool answered);

} // namespace selftest

#endif
