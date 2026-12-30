// SPDX-License-Identifier: MPL-2.0
/* The manager kept alive for iDrive's own short displays: the plugin's hold
 * (nbt/gui/hmi_hold.hpp), the context rule and the marker
 * (nbt/gui/brief_aside.hpp) and the GUI's step for each signal. */
#include "nbt/gui/app_return.hpp"
#include "nbt/gui/brief_aside.hpp"
#include "nbt/gui/hmi_hold.hpp"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        if (!(condition)) {                                                                        \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition);          \
            exit(1);                                                                               \
        }                                                                                          \
    } while (0)

using namespace nbt::gui;

namespace {

const unsigned POLL = HoldPoll;
const unsigned KEEP = HoldKeepAside;
const unsigned RESUME = HoldResume;
const unsigned ASIDE = HoldAside;
const int kShort = 1695; // Driving Experience Control, measured
const int kOther = 1234; // not listed
uint64_t now = 5000;

unsigned pollAfter(HmiHold &h, uint64_t ms, BriefHint brief, bool running = true) {
    now += ms;
    return h.poll(now, running, HoldYield, brief);
}

/* Entry with no GUI, iDrive held on the blank state, the GUI shown (as
 * test_hmi_hold.cpp's open_manager). */
void openManager(HmiHold &h) {
    h.reset();
    CHECK(h.entry(now, false) == (HoldSpawn | HoldToParent | POLL));
    h.focus(HoldParent, true, now + 30);
    CHECK(pollAfter(h, kHoldPollMs, BriefNone, false) == (HoldFocus | POLL));
    h.focus(HoldParent, false, now + 30);
    h.focus(HoldBlank, true, now + 40);
    CHECK(pollAfter(h, kHoldPollMs, BriefNone, false) == POLL);
    CHECK(pollAfter(h, kHoldPollMs, BriefNone) == (HoldShow | POLL) && h.phase == HoldOpen);
    CHECK(pollAfter(h, kHoldPollMs, BriefNone) == POLL);
}

/* iDrive takes the blank state; the plugin steps aside after 2 polls. */
unsigned loseBlank(HmiHold &h, BriefHint brief) {
    h.focus(HoldBlank, false, now);
    CHECK(pollAfter(h, kHoldPollMs, brief) == POLL && h.phase == HoldOpen);
    return pollAfter(h, kHoldPollMs, brief);
}

/* The 1695 display: aside at 2.28 s, the blank state back at 8.27 s (car
 * session 20261223T231039Z). The resume comes in the blank event's own poll
 * (plugin.cpp onBlankFocus), with no spawn: the same GUI and worker. */
void test_short_aside_then_return_resumes_without_relaunch() {
    HmiHold h;
    openManager(h);
    CHECK(loseBlank(h, BriefShort) == (KEEP | POLL));
    CHECK(h.phase == HoldSteppedAside && h.kept && !h.shown);
    CHECK(asideStep(SignalAside, KeepAside, false, true, false) == StepKeep);
    for (int i = 0; i < 24; ++i) { // 6 s of polls while iDrive shows it
        CHECK(pollAfter(h, kHoldPollMs, BriefShort) == POLL);
    }
    h.focus(HoldBlank, true, now);
    const unsigned back = pollAfter(h, 0, BriefShort);
    CHECK(back == (RESUME | POLL));
    CHECK(!(back & (HoldSpawn | HoldShow | ASIDE)));
    CHECK(h.phase == HoldOpen && !h.kept && h.shown);
    CHECK(asideStep(SignalShow, KeepResume, false, false, true) == StepResume);
    CHECK(pollAfter(h, kHoldPollMs, BriefShort) == POLL); // resumed once
}

/* Any context not listed: the aside as today, and the GUI closes. */
void test_unlisted_context_closes_as_before() {
    HmiHold h;
    openManager(h);
    CHECK(briefHint(kOther, true, false, 0, now) == BriefOther);
    CHECK(loseBlank(h, briefHint(kOther, true, false, 0, now)) == (ASIDE | POLL));
    CHECK(h.phase == HoldSteppedAside && !h.kept);
    CHECK(asideStep(SignalAside, KeepNone, false, true, false) == StepClose);
    /* The blank state back later is no resume: the hold waits as before. */
    h.focus(HoldBlank, true, now);
    CHECK(pollAfter(h, kHoldPollMs, BriefOther) == POLL && h.phase == HoldSteppedAside);
    /* The context rule: listed and safe, with a loss recorded. */
    CHECK(briefHint(kShort, true, false, 0, now) == BriefShort);
    CHECK(briefHint(kShort, false, false, 0, now) == BriefOther); // unreadable
    CHECK(briefHint(-1, true, false, 0, now) == BriefOther);
    CHECK(briefHint(kShort, true, false, 0, 0) == BriefOther);  // no loss seen
    CHECK(briefHint(kShort, true, true, 0, now) == BriefCar);   // the car needs it
    CHECK(briefHint(kShort, true, true, now, now) == BriefCar); // the car before a key
    CHECK(briefHint(kShort, true, false, now - kBriefKeyMs, now) == BriefDriver); // a key
    CHECK(briefHint(kShort, true, false, now - kBriefKeyMs - 1, now) == BriefShort);
}

/* iDrive never hands back: the keep ends at kBriefAsideMs with the plain
 * aside (the GUI closes, the paused application stopped at 2 minutes as
 * today); the GUI's own bound is later, the return tracker's later still. */
void test_no_return_falls_back_and_two_minute_stop() {
    CHECK(kBriefAsideMs < kBriefGuiMs && kBriefGuiMs < kReturnShownMs);
    CHECK(kReturnShownMs < 120000u); // app_pause.cpp kPausedCloseMs, 2 minutes
    HmiHold h;
    for (int cycle = 0; cycle < 1000; ++cycle) {
        openManager(h);
        CHECK(loseBlank(h, BriefShort) == (KEEP | POLL));
        const uint64_t kept = now;
        unsigned out = POLL;
        while (out == POLL) {
            out = pollAfter(h, kHoldPollMs, BriefShort);
        }
        CHECK(out == (ASIDE | POLL) && now - kept >= kBriefAsideMs &&
              now - kept < kBriefAsideMs + kHoldPollMs);
        CHECK(!h.kept && h.phase == HoldSteppedAside);
        CHECK(pollAfter(h, kHoldPollMs, BriefShort) == POLL); // once
        CHECK(pollAfter(h, kHoldPollMs, BriefShort, false) == 0 && h.phase == HoldIdle);
    }
    CHECK(sizeof(HmiHold) < 256u); // fixed size: nothing grows with the cycles
}

/* A second popup 1 s after the resume is kept again, and resumes again. */
void test_second_popup_one_second_after_resume() {
    HmiHold h;
    openManager(h);
    CHECK(loseBlank(h, BriefShort) == (KEEP | POLL));
    now += 6000;
    h.focus(HoldBlank, true, now);
    CHECK(pollAfter(h, 0, BriefShort) == (RESUME | POLL));
    now += 1000;
    CHECK(loseBlank(h, BriefShort) == (KEEP | POLL) && h.kept);
    CHECK(asideStep(SignalAside, KeepAside, false, true, false) == StepKeep);
    now += 6000;
    h.focus(HoldBlank, true, now);
    CHECK(pollAfter(h, 0, BriefShort) == (RESUME | POLL) && h.phase == HoldOpen);
}

/* iDrive restores our parent rather than the blank state (app_return.hpp's
 * parent return): the hold asks once for the blank state, whose focus
 * resumes. If it never comes, the plain aside follows at kBriefAsideMs and the
 * return tracker brings the application back by that parent focus, as before. */
void test_parent_return_while_kept() {
    HmiHold h;
    openManager(h);
    CHECK(loseBlank(h, BriefShort) == (KEEP | POLL));
    now += 6000;
    h.focus(HoldParent, true, now);
    CHECK(pollAfter(h, 0, BriefShort) == (HoldFocus | POLL) && h.kept);
    CHECK(pollAfter(h, kHoldPollMs, BriefShort) == POLL); // once per parent focus
    h.focus(HoldParent, false, now);
    h.focus(HoldBlank, true, now);
    CHECK(pollAfter(h, 0, BriefShort) == (RESUME | POLL) && h.phase == HoldOpen);

    openManager(h);
    CHECK(loseBlank(h, BriefShort) == (KEEP | POLL));
    AppReturn tracker; // the GUI's note, written as it paused the application
    tracker.left("app", ReturnShown, ReturnForCar, now);
    now += 6000;
    h.focus(HoldParent, true, now);
    CHECK(pollAfter(h, 0, BriefShort) == (HoldFocus | POLL));
    unsigned out = POLL;
    while (out == POLL) {
        out = pollAfter(h, kHoldPollMs, BriefShort);
    }
    CHECK(out == (ASIDE | POLL) && !h.kept);
    CHECK(tracker.poll(now, false, true, false, 0, h.parentMs) == ReturnNone); // GUI open
    CHECK(tracker.poll(now + kHoldPollMs, false, false, false, 0, h.parentMs) == ReturnShown);
}

/* During an installation the aside is unchanged: hidden, the worker going on,
 * never kept; a resume then does nothing. */
void test_aside_during_install_unchanged() {
    CHECK(asideStep(SignalAside, KeepAside, true, true, false) == StepHide);
    CHECK(asideStep(SignalAside, KeepNone, true, true, false) == StepHide);
    CHECK(asideStep(SignalShow, KeepResume, true, false, true) == StepNothing);
    CHECK(asideStep(SignalShow, KeepNone, true, false, false) == StepShow);
    CHECK(asideStep(SignalPause, KeepNone, true, true, false) == StepPause);
}

/* The keep ends on a key or the car, or a context not listed for
 * kBriefOtherMs in a row; the manager list on the panel is never kept. */
void test_keep_ends_for_the_driver_and_other_contexts() {
    HmiHold h;
    openManager(h);
    CHECK(loseBlank(h, BriefShort) == (KEEP | POLL));
    CHECK(pollAfter(h, kHoldPollMs, BriefDriver) == (ASIDE | POLL) && !h.kept);

    openManager(h);
    CHECK(loseBlank(h, BriefShort) == (KEEP | POLL));
    CHECK(pollAfter(h, kHoldPollMs, BriefCar) == (ASIDE | POLL) && !h.kept);

    openManager(h);
    CHECK(loseBlank(h, BriefShort) == (KEEP | POLL));
    CHECK(pollAfter(h, kHoldPollMs, BriefOther) == POLL);
    CHECK(pollAfter(h, 650, BriefOther) == POLL);                      // 650 ms: still kept
    CHECK(pollAfter(h, 250, BriefOther) == POLL);                      // 900 ms: still kept
    CHECK(pollAfter(h, 100, BriefOther) == (ASIDE | POLL) && !h.kept); // 1000 ms

    openManager(h);
    CHECK(loseBlank(h, BriefShort) == (KEEP | POLL));
    CHECK(pollAfter(h, kHoldPollMs, BriefOther) == POLL);
    CHECK(pollAfter(h, 650, BriefOther) == POLL);
    CHECK(pollAfter(h, kHoldPollMs, BriefShort) == POLL);   // back on the listed display
    CHECK(pollAfter(h, 900, BriefOther) == POLL && h.kept); // counted again

    /* The manager's list (no application): closed as before. */
    CHECK(asideStep(SignalAside, KeepAside, false, false, false) == StepClose);
    /* The driver opens the manager while kept: its list, and the keep cleared. */
    CHECK(asideStep(SignalShow, KeepNone, false, false, true) == StepShow);
    CHECK((h.entry(now, true) & HoldToParent) && !h.kept);
}

/* The car wins when iDrive gives focus back (review of PR 24): reverse or a
 * call while the display is up, and the blank or the parent state back before
 * the next poll (the focus event's own poll, plugin.cpp onBlankFocus and
 * onParentFocus): neither a resume nor a hold over the camera, the plain aside
 * (the GUI closes; the return tracker brings the application back after). */
void test_car_wins_when_focus_comes_back() {
    HmiHold h;
    openManager(h);
    CHECK(loseBlank(h, BriefShort) == (KEEP | POLL));
    now += 3000;
    h.focus(HoldBlank, true, now);
    unsigned out = h.poll(now, true, BriefCar);
    CHECK(out == (ASIDE | POLL) && !h.kept && h.phase == HoldSteppedAside);
    CHECK(!(out & (RESUME | HoldFocus | HoldShow)));
    CHECK(pollAfter(h, kHoldPollMs, BriefCar) == POLL); // and no resume later
    CHECK(pollAfter(h, kHoldPollMs, BriefNone) == POLL && !h.shown);

    openManager(h);
    CHECK(loseBlank(h, BriefShort) == (KEEP | POLL));
    now += 3000;
    h.focus(HoldParent, true, now);
    out = h.poll(now, true, BriefCar);
    CHECK(out == (ASIDE | POLL) && !h.kept);
    CHECK(!(out & (RESUME | HoldFocus | HoldToParent | HoldReopen)));
    CHECK(pollAfter(h, kHoldPollMs, BriefCar) == POLL); // no hold on the blank state

    /* Once the car no longer needs it, a hand-back resumes as before. */
    openManager(h);
    CHECK(loseBlank(h, BriefShort) == (KEEP | POLL));
    CHECK(pollAfter(h, kHoldPollMs, BriefShort) == POLL && h.kept);
    h.focus(HoldBlank, true, now);
    CHECK(h.poll(now, true, BriefShort) == (RESUME | POLL));
}

/* The marker: only its own sequence and its two words count. */
void test_marker_names_its_own_signal_only() {
    char path[128];
    snprintf(path, sizeof(path), "%s/nbt-brief-aside-%d",
             getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp", static_cast<int>(getpid()));
    char keep[160];
    CHECK(holdKeepPath(path, keep, sizeof(keep)) == 0 && strstr(keep, "-keep"));
    char small[8];
    CHECK(holdKeepPath(path, small, sizeof(small)) == -1);
    unlink(keep);
    CHECK(holdKeepRead(keep, 7) == KeepNone); // missing
    CHECK(holdKeepWrite(keep, 7, KeepAside) == 0 && holdKeepRead(keep, 7) == KeepAside);
    CHECK(holdKeepRead(keep, 8) == KeepNone); // another signal's
    CHECK(holdKeepWrite(keep, 8, KeepResume) == 0 && holdKeepRead(keep, 8) == KeepResume);
    CHECK(holdKeepWrite(keep, 9, KeepNone) == -1);
    CHECK(holdKeepParse("7 keep\n", 7, 7) == KeepAside);
    CHECK(holdKeepParse("7 keep", 6, 7) == KeepNone);                       // cut short
    CHECK(holdKeepParse("7 kept\n", 7, 7) == KeepNone);                     // garbled
    CHECK(holdKeepParse("07 keep\n", 8, 7) == KeepNone);                    // not canonical
    CHECK(holdKeepParse("", 0, 7) == KeepNone);                             // empty
    CHECK(holdKeepParse("99999999999999999999 keep\n", 26, 7) == KeepNone); // overflow
    unlink(keep);
}

} // namespace

int main() {
    test_short_aside_then_return_resumes_without_relaunch();
    test_unlisted_context_closes_as_before();
    test_no_return_falls_back_and_two_minute_stop();
    test_second_popup_one_second_after_resume();
    test_parent_return_while_kept();
    test_aside_during_install_unchanged();
    test_keep_ends_for_the_driver_and_other_contexts();
    test_car_wins_when_focus_comes_back();
    test_marker_names_its_own_signal_only();
    puts("brief aside tests passed");
    return 0;
}
