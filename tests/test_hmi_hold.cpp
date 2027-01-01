// SPDX-License-Identifier: MPL-2.0
#include "../plugin/media_focus.hpp"
#include "nbt/gui/car_data_relay.hpp"
#include "nbt/gui/hmi_hold.hpp"
#include "nbt/gui/left_over.hpp"
#include "nbt/gui/own_popup.hpp"
#include "nbt/gui/phone_show.hpp"
#include "nbt/gui/shortcut_record.hpp"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        if (!(condition)) {                                                                        \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition);          \
            exit(1);                                                                               \
        }                                                                                          \
    } while (0)

enum {
    POLL = nbt::gui::HoldPoll,
    FOCUS = nbt::gui::HoldFocus,
    PARENT = nbt::gui::HoldToParent,
    SHOW = nbt::gui::HoldShow
};

static uint64_t now = 5000;

static unsigned poll_after(nbt::gui::HmiHold *h, uint64_t ms, int running) {
    now += ms;
    return h->poll(now, running);
}

/* iDrive reaches the parent state, the plugin holds it on the blank one. */
static void reach_blank(nbt::gui::HmiHold *h, int running) {
    h->focus(nbt::gui::HoldParent, 1, now + 30);
    CHECK(poll_after(h, nbt::gui::kHoldPollMs, running) == (FOCUS | POLL)); /* at once */
    h->focus(nbt::gui::HoldParent, 0, now + 30);
    h->focus(nbt::gui::HoldBlank, 1, now + 40);
}

/* Entry selected with no GUI: spawn, open the parent (iDrive ignores the
 * blank state's event from its list), hold, and once the GUI runs show it. */
static void open_manager(nbt::gui::HmiHold *h) {
    h->reset();
    CHECK(h->poll(now, false) == 0);
    CHECK(h->entry(now, false) == (nbt::gui::HoldSpawn | PARENT | POLL));
    CHECK(h->phase == nbt::gui::HoldStarting);
    reach_blank(h, 0);
    CHECK(poll_after(h, nbt::gui::kHoldPollMs, 0) == POLL && h->phase == nbt::gui::HoldStarting);
    CHECK(poll_after(h, nbt::gui::kHoldPollMs, 1) == (SHOW | POLL) &&
          h->phase == nbt::gui::HoldOpen);
    CHECK(poll_after(h, nbt::gui::kHoldPollMs, 1) == POLL); /* shown once */
}

static void test_back_is_held_and_exit_releases(void) {
    nbt::gui::HmiHold h;
    open_manager(&h);
    CHECK(poll_after(&h, 5000, 1) == POLL);
    /* BACK: iDrive pops the blank state to its parent; the plugin returns. */
    h.focus(nbt::gui::HoldBlank, 0, now);
    h.focus(nbt::gui::HoldParent, 1, now + 5);
    CHECK(poll_after(&h, nbt::gui::kHoldPollMs, 1) == (FOCUS | POLL));
    CHECK(poll_after(&h, 10, 1) == POLL); /* waits for iDrive */
    h.focus(nbt::gui::HoldParent, 0, now);
    h.focus(nbt::gui::HoldBlank, 1, now);
    CHECK(h.tries == 0 && poll_after(&h, nbt::gui::kHoldPollMs, 1) == POLL);
    /* Repeated BACK keeps being held. */
    for (int i = 0; i < 10; ++i) {
        h.focus(nbt::gui::HoldBlank, 0, now);
        h.focus(nbt::gui::HoldParent, 1, now);
        CHECK(poll_after(&h, nbt::gui::kHoldPollMs, 1) == (FOCUS | POLL));
        h.focus(nbt::gui::HoldParent, 0, now);
        h.focus(nbt::gui::HoldBlank, 1, now);
    }
    CHECK(h.phase == nbt::gui::HoldOpen);
    /* The GUI exits: return iDrive to the entry's list, once. */
    CHECK(poll_after(&h, nbt::gui::kHoldPollMs, 0) == nbt::gui::HoldRelease &&
          h.phase == nbt::gui::HoldIdle);
    CHECK(poll_after(&h, nbt::gui::kHoldPollMs, 0) == 0);

    /* Leaving by BACK from the manager's first screen: iDrive is on the parent. */
    open_manager(&h);
    h.focus(nbt::gui::HoldBlank, 0, now);
    h.focus(nbt::gui::HoldParent, 1, now);
    CHECK(poll_after(&h, nbt::gui::kHoldPollMs, 0) == nbt::gui::HoldRelease);
}

static void test_hard_key_steps_aside(void) {
    nbt::gui::HmiHold h;
    open_manager(&h);
    /* NAV, MEDIA, a warning or a camera view: iDrive leaves for its own state. */
    h.focus(nbt::gui::HoldBlank, 0, now);
    CHECK(poll_after(&h, nbt::gui::kHoldPollMs, 1) == POLL && h.phase == nbt::gui::HoldOpen);
    CHECK(poll_after(&h, nbt::gui::kHoldPollMs, 1) == (nbt::gui::HoldAside | POLL) &&
          h.phase == nbt::gui::HoldSteppedAside);
    /* Aside: no focus events while the GUI stays (it does during an installation). */
    CHECK(poll_after(&h, 5000, 1) == POLL);
    /* The entry brings it back, once iDrive is held again. */
    CHECK(h.entry(now, true) == (PARENT | POLL) && h.phase == nbt::gui::HoldOpen);
    reach_blank(&h, 1);
    CHECK(poll_after(&h, nbt::gui::kHoldPollMs, 1) == (SHOW | POLL));
    CHECK(poll_after(&h, nbt::gui::kHoldPollMs, 1) == POLL);
    /* Aside again, then the GUI exits: iDrive stays where the driver went. */
    h.focus(nbt::gui::HoldBlank, 0, now);
    CHECK(poll_after(&h, 2 * nbt::gui::kHoldPollMs, 1) == (nbt::gui::HoldAside | POLL));
    CHECK(poll_after(&h, nbt::gui::kHoldPollMs, 0) == 0 && h.phase == nbt::gui::HoldIdle);
}

static void test_bluetooth_media_focus(void) {
    using namespace nbt::gui;
    HmiHold h;
    open_manager(&h);
    nbt::plugin::MediaFocus media;
    media.lost(now, 17);
    h.focus(HoldBlank, false, now);
    CHECK(h.poll(now + 250, true, media.poll(now + 250, 0, 0, 17, now, true)) ==
          (HoldPause | POLL));
    CHECK(media.poll(now + 1000, now + 300, 0, 18, now + 800, true) == HoldWait);
    CHECK(media.poll(now + 1000, now + 300, 0, 17, now, true) == HoldWait);
    CHECK(media.poll(now + 1000, now + 300, now - 100, 17, now + 800, true) == HoldYield);
    CHECK(media.poll(now + 1000, now + 300, 0, 17, now + 800, false) == HoldYield);
    const HoldInterruption recover = media.poll(now + 1000, now + 300, 0, 17, now + 800, true);
    CHECK(recover == HoldRecover);
    CHECK(h.poll(now + 1000, true, recover) == (PARENT | POLL));
    CHECK(h.poll(now + 1250, true, recover) == POLL);
    h.focus(HoldBlank, true, now + 1300);
    CHECK(h.poll(now + 1400, true, recover) == (SHOW | POLL));
    CHECK(media.poll(now + 2250, now + 300, 0, 17, now + 800, true) == HoldYield);
}

static void test_refused_focus_and_failed_start(void) {
    nbt::gui::HmiHold h;
    h.reset();
    /* iDrive ignores the parent event (a popup is open, or after a start its
     * restored menu): retry from the entry's list, then give up holding. Never
     * held, the GUI is never told to show by the hold: once the last try had
     * its second, `unanswered` has the window shown over iDrive's screen as
     * for a phone (car, 0.35.2: after a USB phone left). */
    CHECK(h.entry(now, false) == (nbt::gui::HoldSpawn | PARENT | POLL));
    CHECK(poll_after(&h, nbt::gui::kHoldPollMs, 1) == POLL);
    CHECK(poll_after(&h, 1000, 1) == (nbt::gui::HoldReopen | POLL));
    CHECK(poll_after(&h, 1000, 1) == (nbt::gui::HoldReopen | POLL));
    CHECK(poll_after(&h, 1000, 1) == (nbt::gui::HoldReopen | POLL));
    CHECK(h.tries == nbt::gui::kHoldTries && !h.unanswered);
    CHECK(poll_after(&h, 999, 1) == POLL && !h.unanswered);
    CHECK(poll_after(&h, 1, 1) == POLL && h.unanswered);
    CHECK(poll_after(&h, 5000, 1) == POLL && h.unanswered);
    /* A late answer: the hold goes on as usual. */
    h.focus(nbt::gui::HoldParent, 1, now);
    CHECK(!h.unanswered);
    CHECK(poll_after(&h, nbt::gui::kHoldPollMs, 1) == (FOCUS | POLL));
    /* Selecting the entry again starts over. */
    h.reset();
    CHECK(h.entry(now, true) == (PARENT | POLL));
    for (int i = 0; i < 4; ++i) {
        (void)poll_after(&h, 1000, 1);
    }
    CHECK(h.unanswered);
    CHECK(h.entry(now, true) == (PARENT | POLL) && !h.unanswered);
    /* Without a GUI it never shows: the start timeout ends the hold. */
    h.reset();
    CHECK(h.entry(now, false) & nbt::gui::HoldSpawn);
    for (int i = 0; i < 5; ++i) {
        (void)poll_after(&h, 1000, 0);
    }
    CHECK(!h.unanswered);
    /* The reopen worked: the parent opens, the blank state follows, shown. */
    h.reset();
    CHECK(h.entry(now, true) == (PARENT | POLL));
    CHECK(poll_after(&h, 1000, 1) == (nbt::gui::HoldReopen | POLL));
    h.focus(nbt::gui::HoldParent, 1, now);
    CHECK(poll_after(&h, nbt::gui::kHoldPollMs, 1) == (FOCUS | POLL));
    h.focus(nbt::gui::HoldBlank, 1, now);
    CHECK(poll_after(&h, nbt::gui::kHoldPollMs, 1) == (SHOW | POLL));
    /* The parent opened but the blank state refused: retried, never shown. */
    h.reset();
    CHECK(h.entry(now, true) == (PARENT | POLL));
    h.focus(nbt::gui::HoldParent, 1, now);
    CHECK(poll_after(&h, nbt::gui::kHoldPollMs, 1) == (FOCUS | POLL));
    CHECK(poll_after(&h, 1000, 1) == (FOCUS | POLL));
    CHECK(poll_after(&h, 1000, 1) == (FOCUS | POLL));
    CHECK(poll_after(&h, 1000, 1) == POLL && poll_after(&h, 5000, 1) == POLL);
    CHECK(!h.unanswered); /* on the parent: iDrive answered */
    h.reset();
    CHECK(poll_after(&h, nbt::gui::kHoldPollMs, 0) == 0 && h.phase == nbt::gui::HoldIdle);

    /* The launcher never starts a GUI: the hold ends after the start timeout. */
    h.reset();
    CHECK(h.entry(now, false) & nbt::gui::HoldSpawn);
    h.focus(nbt::gui::HoldBlank, 1, now);
    CHECK(poll_after(&h, nbt::gui::kHoldStartMs - 1, 0) == POLL);
    /* Selecting the entry again while starting only holds again. */
    CHECK(h.entry(now, false) == (FOCUS | POLL) && h.phase == nbt::gui::HoldStarting);
    CHECK(poll_after(&h, 1, 0) == nbt::gui::HoldRelease && h.phase == nbt::gui::HoldIdle);

    /* Leaving while the GUI starts: it is told to step aside once it runs. */
    h.reset();
    CHECK(h.entry(now, false) & nbt::gui::HoldSpawn);
    h.focus(nbt::gui::HoldBlank, 1, now);
    h.focus(nbt::gui::HoldBlank, 0, now + 100);
    CHECK(poll_after(&h, 2000, 0) == POLL && h.phase == nbt::gui::HoldStarting);
    CHECK(poll_after(&h, nbt::gui::kHoldPollMs, 1) == (nbt::gui::HoldAside | POLL));

    /* Entry selected while a GUI already runs (opened before the HMI restarted). */
    h.reset();
    CHECK(h.entry(now, true) == (PARENT | POLL) && h.phase == nbt::gui::HoldOpen);
    reach_blank(&h, 1);
    CHECK(poll_after(&h, nbt::gui::kHoldPollMs, 1) == (SHOW | POLL));
}

static void test_phone_open(void) {
    nbt::gui::HmiHold h;
    /* Opened for a paired phone: iDrive is on any screen. The hold sends no
     * event of its own (the window covers iDrive without it, phone_show.hpp)
     * unless iDrive is on the parent state; from there as from the entry. */
    h.reset();
    CHECK(h.entry(now, false, true) == (nbt::gui::HoldSpawn | POLL));
    CHECK(h.phase == nbt::gui::HoldStarting && h.tries == 0 && h.phone);
    CHECK(poll_after(&h, 1000, 1) == POLL && poll_after(&h, 9000, 1) == POLL && h.tries == 0);
    h.focus(nbt::gui::HoldParent, 1, now + 30);
    CHECK(poll_after(&h, nbt::gui::kHoldPollMs, 1) == (FOCUS | POLL));
    h.focus(nbt::gui::HoldParent, 0, now);
    h.focus(nbt::gui::HoldBlank, 1, now);
    CHECK(poll_after(&h, nbt::gui::kHoldPollMs, 1) == (SHOW | POLL) && h.shown);
    /* The blank state refused: 50 is retried as for the entry. */
    h.reset();
    CHECK(h.entry(now, true, true) == POLL);
    CHECK(poll_after(&h, 5000, 1) == POLL);
    h.focus(nbt::gui::HoldParent, 1, now);
    CHECK(poll_after(&h, nbt::gui::kHoldPollMs, 1) == (FOCUS | POLL));
    CHECK(poll_after(&h, 1000, 1) == (FOCUS | POLL) && poll_after(&h, 1000, 1) == (FOCUS | POLL));
    /* The plugin's poll read its clock just before opening for the phone
     * (car, 0.18.2): that older clock is no time yet, the hold goes on. */
    h.reset();
    CHECK(h.entry(now + 1, false, true) == (nbt::gui::HoldSpawn | POLL));
    CHECK(h.poll(now, 0) == POLL && h.phase == nbt::gui::HoldStarting);
    CHECK(poll_after(&h, nbt::gui::kHoldPollMs, 1) == POLL && h.phase == nbt::gui::HoldOpen);
    h.focus(nbt::gui::HoldParent, 1, now + 10);
    CHECK(poll_after(&h, nbt::gui::kHoldPollMs, 1) == (FOCUS | POLL));
    h.focus(nbt::gui::HoldParent, 0, now + 10);
    h.focus(nbt::gui::HoldBlank, 1, now + 20);
    CHECK(poll_after(&h, nbt::gui::kHoldPollMs, 1) == (SHOW | POLL) && h.shown);
    /* Left the blank state after this poll's clock read: not yet stepped aside. */
    h.focus(nbt::gui::HoldBlank, 0, now + 600);
    CHECK(h.poll(now, 1) == POLL && h.phase == nbt::gui::HoldOpen);
    /* BACK to the parent in a phone's session holds again with 50. */
    h.focus(nbt::gui::HoldParent, 1, now + 700);
    CHECK(poll_after(&h, 800, 1) == (FOCUS | POLL));
    /* Never held: the manager closing sends nothing, iDrive stays where it was. */
    h.reset();
    CHECK(h.entry(now, false, true) == (nbt::gui::HoldSpawn | POLL));
    CHECK(poll_after(&h, 1000, 1) == POLL && poll_after(&h, 600000, 1) == POLL);
    CHECK(poll_after(&h, 250, 0) == 0 && h.phase == nbt::gui::HoldIdle);
    /* An application of ours holds iDrive on the blank state: the manager's
     * hold takes it over there (50), shows, and releases when it closes. */
    h.reset();
    h.focus(nbt::gui::HoldBlank, 1, now);
    CHECK(h.entry(now, false, true) == (nbt::gui::HoldSpawn | FOCUS | POLL));
    CHECK(poll_after(&h, 1000, 1) == (SHOW | POLL) && h.shown);
    CHECK(poll_after(&h, 250, 0) == nbt::gui::HoldRelease);
    /* The entry selected afterwards is the driver's: 52, then 51 and 52. */
    h.reset();
    CHECK(h.entry(now, true, true) == POLL);
    CHECK(h.entry(now, true) == (PARENT | POLL) && !h.phone);
    CHECK(poll_after(&h, 1000, 1) == (nbt::gui::HoldReopen | POLL));
}

/* The phone's opening shows the window over iDrive's screen without a hold
 * (nbt/gui/phone_show.hpp). poll(now, opening, ready, reached, safe, context). */
static void test_phone_show(void) {
    typedef nbt::gui::PhoneShow S;
    S s;
    s.reset();
    /* Shown as soon as the GUI runs, on any screen: media (car, 0.18.3: 3),
     * the welcome screen (1171), a screen not known yet. */
    CHECK(s.poll(1000, false, true, false, true, 3) == S::None && !s.on);
    CHECK(s.poll(1000, true, false, false, true, 3) == S::None && !s.on);
    CHECK(s.poll(1000, true, true, false, false, 3) == S::None && !s.on); /* a camera view */
    CHECK(s.poll(1000, true, true, false, true, 3) == S::Show && s.on && s.screen == 3);
    CHECK(s.poll(1250, false, true, false, true, 3) == S::None && s.on);
    CHECK(s.poll(600000, false, true, false, true, 3) == S::None && s.on);
    /* The driver closes the manager: over, nothing sent (iDrive never left). */
    CHECK(s.poll(600250, false, false, false, true, 3) == S::None && !s.on);
    /* iDrive needs its screen: a call, NAV, a warning, one of its popups. A
     * change of a second sends the manager aside; a shorter one does not. */
    CHECK(s.poll(1000, true, true, false, true, 3) == S::Show);
    CHECK(s.poll(1250, false, true, false, true, 40) == S::None);
    CHECK(s.poll(2000, false, true, false, true, 3) == S::None && s.changed == -1);
    CHECK(s.poll(2250, false, true, false, true, -1) == S::None); /* unknown: no change */
    CHECK(s.poll(3000, false, true, false, true, 40) == S::None);
    CHECK(s.poll(3500, false, true, false, true, 41) == S::None && s.changed == 41);
    CHECK(s.poll(4499, false, true, false, true, 41) == S::None);
    CHECK(s.poll(4500, false, true, false, true, 41) == S::Aside && !s.on);
    /* A camera view, reverse gear or park assist: aside at once. */
    CHECK(s.poll(1000, true, true, false, true, 3) == S::Show);
    CHECK(s.poll(1250, false, true, false, false, 3) == S::Aside && !s.on);
    /* The car switches on under the manager: from the welcome screen iDrive
     * shows its first screen, which is then the one watched. */
    CHECK(s.poll(1000, true, true, false, true, nbt::gui::kWelcomeScreen) == S::Show);
    CHECK(s.poll(2000, false, true, false, true, 3) == S::None);
    CHECK(s.poll(3000, false, true, false, true, 3) == S::None && s.on && s.screen == 3);
    CHECK(s.poll(3250, false, true, false, true, 40) == S::None);
    CHECK(s.poll(4250, false, true, false, true, 40) == S::Aside);
    /* Unknown when shown: the first screen known is the one watched. */
    CHECK(s.poll(1000, true, true, false, true, -1) == S::Show);
    CHECK(s.poll(1250, false, true, false, true, 3) == S::None && s.screen == 3);
    /* iDrive on the manager's states already (an application of ours held
     * it): the hold shows the window, not this. */
    s.reset();
    CHECK(s.poll(1000, true, true, true, true, 50002) == S::None && !s.on);
    CHECK(s.poll(1000, true, true, false, true, 3) == S::Show);
    CHECK(s.poll(1250, false, true, true, true, 50002) == S::Held && !s.on);
}

/* A number key an application leaves to iDrive, pressed while the window is shown
 * without a hold (issue 17, 0.57.0: shortcut 6 = CarPlay over iDrive's CarPlay
 * screen did nothing, the second time). poll(..., context, pressMs). */
static void test_phone_show_number_key(void) {
    typedef nbt::gui::PhoneShow S;
    S s;
    s.reset();
    /* The key that opened the application (pressed before it showed) is none. */
    CHECK(s.poll(10000, true, true, false, true, 2287, 9000) == S::Show && !s.key);
    CHECK(s.poll(10250, false, true, false, true, 2287, 9000) == S::None);
    CHECK(s.poll(15000, false, true, false, true, 2287, 9000) == S::None && s.on);
    /* Pressed over an unchanged screen: aside a second after the press. */
    CHECK(s.poll(20250, false, true, false, true, 2287, 20100) == S::None && s.key);
    CHECK(s.poll(21000, false, true, false, true, 2287, 20100) == S::None && s.on);
    CHECK(s.poll(21100, false, true, false, true, 2287, 20100) == S::Aside && !s.on && s.byKey);
    /* The application again over the same screen, the key again: aside again. */
    CHECK(s.poll(30000, true, true, false, true, 2287, 20100) == S::Show && !s.byKey);
    CHECK(s.poll(31250, false, true, false, true, 2287, 20100) == S::None && s.on && !s.key);
    CHECK(s.poll(40000, false, true, false, true, 2287, 39900) == S::None);
    CHECK(s.poll(40900, false, true, false, true, 2287, 39900) == S::Aside && s.byKey);
    /* A finger resting on a key is no press: the shim reports none (pressMs
     * stays), as an older shim never does (0). */
    CHECK(s.poll(50000, true, true, false, true, 2287, 39900) == S::Show);
    CHECK(s.poll(60000, false, true, false, true, 2287, 39900) == S::None);
    CHECK(s.poll(600000, false, true, false, true, 2287, 0) == S::None && s.on && !s.key);
    /* The favourite changes iDrive's screen: aside as for any change, a second
     * after the new screen (not for the key), and the welcome screen's rule stays. */
    CHECK(s.poll(700000, false, true, false, true, 2287, 699900) == S::None && s.key);
    CHECK(s.poll(700250, false, true, false, true, 40, 699900) == S::None);
    CHECK(s.poll(701000, false, true, false, true, 40, 699900) == S::None && s.on);
    CHECK(s.poll(701250, false, true, false, true, 40, 699900) == S::Aside && !s.byKey);
    /* The screen not known: a press still shows the driver iDrive. */
    CHECK(s.poll(800000, true, true, false, true, -1, 699900) == S::Show);
    CHECK(s.poll(801000, false, true, false, true, -1, 800500) == S::None);
    CHECK(s.poll(801500, false, true, false, true, -1, 800500) == S::Aside && s.byKey);
    /* With a hold (iDrive on the manager's states) nothing changes: never on,
     * and a window taken over by the hold is the hold's. */
    s.reset();
    CHECK(s.poll(1000, true, true, true, true, 50002, 0) == S::None && !s.on);
    CHECK(s.poll(5000, false, true, true, true, 50002, 4000) == S::None && !s.on);
    CHECK(s.poll(9000, false, true, true, true, 50002, 4000) == S::None && !s.on);
    CHECK(s.poll(10000, true, true, false, true, 3, 4000) == S::Show);
    CHECK(s.poll(11000, false, true, true, true, 50002, 10500) == S::Held && !s.on);
    CHECK(s.poll(12000, false, true, true, true, 50002, 10500) == S::None);
    /* The manager closed with a press waiting, a camera view: as before. */
    CHECK(s.poll(20000, true, true, false, true, 3, 10500) == S::Show);
    CHECK(s.poll(20500, false, false, false, true, 3, 20400) == S::None && !s.on);
    CHECK(s.poll(30000, true, true, false, true, 3, 20400) == S::Show);
    CHECK(s.poll(30500, false, true, false, false, 3, 30400) == S::Aside && !s.byKey);
}

static void test_signal_file(void) {
    static const char *bad[] = {"",
                                "aside\n",
                                " aside\n",
                                "1 aside",
                                "1 aside\n\n",
                                "1  aside\n",
                                "01 aside\n",
                                "1 Aside\n",
                                "1 hide\n",
                                "-1 show\n",
                                "1 show",
                                "18446744073709551616 show\n",
                                "1x show\n",
                                "123456789012345678901 show\n",
                                "1 show\nmore\n"};
    char path[] = "/tmp/nbt-hold-XXXXXX";
    uint64_t sequence = 0;
    nbt::gui::HoldSignal signal = nbt::gui::SignalShow;
    size_t i;
    CHECK(nbt::gui::holdSignalParse("0 aside\n", 8, sequence, signal) == 0 && sequence == 0 &&
          signal == nbt::gui::SignalAside);
    CHECK(nbt::gui::holdSignalParse("18446744073709551615 show\n", 26, sequence, signal) == 0 &&
          sequence == UINT64_MAX && signal == nbt::gui::SignalShow);
    CHECK(nbt::gui::holdSignalParse("7 front\n", 8, sequence, signal) == 0 && sequence == 7 &&
          signal == nbt::gui::SignalFront);
    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        CHECK(nbt::gui::holdSignalParse(bad[i], strlen(bad[i]), sequence, signal) == -1);
    }
    {
        int fd = mkstemp(path);
        CHECK(fd >= 0 && close(fd) == 0 && unlink(path) == 0);
    }
    CHECK(nbt::gui::holdSignalRead(path, sequence, signal) == 1);
    CHECK(nbt::gui::holdSignalWrite(path, 42, nbt::gui::SignalAside) == 0);
    CHECK(nbt::gui::holdSignalRead(path, sequence, signal) == 0 && sequence == 42 &&
          signal == nbt::gui::SignalAside);
    CHECK(nbt::gui::holdSignalWrite(path, 43, nbt::gui::SignalShow) == 0);
    CHECK(nbt::gui::holdSignalRead(path, sequence, signal) == 0 && sequence == 43 &&
          signal == nbt::gui::SignalShow);
    CHECK(nbt::gui::holdSignalWrite(path, 44, nbt::gui::SignalFront) == 0);
    CHECK(nbt::gui::holdSignalRead(path, sequence, signal) == 0 && sequence == 44 &&
          signal == nbt::gui::SignalFront);
    {
        FILE *file = fopen(path, "w");
        CHECK(file && fputs("", file) >= 0 && fclose(file) == 0);
    }
    CHECK(nbt::gui::holdSignalRead(path, sequence, signal) == -1); /* truncated mid-write */
    {
        FILE *file = fopen(path, "w");
        CHECK(file);
        for (i = 0; i < 100; ++i) {
            fputc('1', file);
        }
        CHECK(fclose(file) == 0);
    }
    CHECK(nbt::gui::holdSignalRead(path, sequence, signal) == -1);
    CHECK(unlink(path) == 0);
    CHECK(nbt::gui::holdSignalRead("/tmp", sequence, signal) == -1); /* not a regular file */
}

static void test_liveness(void) {
    char path[] = "/tmp/nbt-live-XXXXXX";
    int fd = mkstemp(path);
    CHECK(fd >= 0 && close(fd) == 0 && unlink(path) == 0);
    CHECK(nbt::gui::holdLivenessWrite(path, getpid(), now) == 0);
    CHECK(nbt::gui::holdLivenessRead(path, now));
    CHECK(nbt::gui::holdLivenessRead(path, now + nbt::gui::kHoldLivenessMs));
    CHECK(!nbt::gui::holdLivenessRead(path, now + nbt::gui::kHoldLivenessMs + 1));
    /* A menu that stands still for as long as the launcher lets it (3 s, looked at each 100 ms)
     * keeps the hold: let go before, it stayed on the panel and heard of no camera or call. */
    CHECK(nbt::gui::holdLivenessRead(path, now + 3200));
    CHECK(!nbt::gui::holdLivenessRead(path, now - 1));
    CHECK(nbt::gui::holdLivenessWrite(path, getpid(), now + 5000) == 0);
    CHECK(!nbt::gui::holdLivenessRead(path, now));
    pid_t child = fork();
    CHECK(child >= 0);
    if (!child) {
        _exit(0);
    }
    CHECK(waitpid(child, NULL, 0) == child);
    CHECK(nbt::gui::holdLivenessWrite(path, child, now) == 0);
    CHECK(!nbt::gui::holdLivenessRead(path, now));
    CHECK(unlink(path) == 0);
    CHECK(!nbt::gui::holdLivenessRead(path, now));
    CHECK(nbt::gui::holdLivenessWrite(path, 0, now) == -1);
}

static void test_shmem_hardening(void) {
    char base[] = "/tmp/nbt-sec-XXXXXX";
    char victim[] = "/tmp/nbt-victim-XXXXXX";
    int fd = mkstemp(base);
    int vfd = mkstemp(victim);
    CHECK(fd >= 0 && vfd >= 0 && close(fd) == 0 && close(vfd) == 0 && unlink(base) == 0);
    CHECK(nbt::gui::holdSignalWrite(base, 10, nbt::gui::SignalShow) == 0);
    struct stat st;
    CHECK(lstat(base, &st) == 0 && (st.st_mode & 0777) == 0600);
    CHECK(chmod(base, 0602) == 0);
    uint64_t seq = 0;
    nbt::gui::HoldSignal sig = nbt::gui::SignalAside;
    CHECK(nbt::gui::holdSignalRead(base, seq, sig) == nbt::gui::HoldReadError);
    CHECK(nbt::gui::holdSignalWrite(base, 11, nbt::gui::SignalAside) == -1);
    CHECK(unlink(base) == 0);
    CHECK(symlink(victim, base) == 0);
    CHECK(nbt::gui::holdSignalWrite(base, 12, nbt::gui::SignalShow) == -1);
    CHECK(nbt::gui::holdSignalRead(base, seq, sig) == nbt::gui::HoldReadError);
    CHECK(unlink(base) == 0 && unlink(victim) == 0);
}

static nbt::gui::AppRequest request(const char *app, uint64_t sequence, nbt_hold_word word) {
    nbt::gui::AppRequest r;
    memset(&r, 0, sizeof(r));
    strcpy(r.app, app);
    r.sequence = sequence;
    r.word = word;
    return r;
}

/* An application's hold: held on the blank state, kept through BACK, peek
 * enforces nothing, iDrive taking the screen says aside (once), a new
 * request holds again, release and a stale request release, the manager and
 * another application take it over. */
static void test_application_hold(void) {
    nbt::gui::AppHold a;
    char who[NBT_HOLD_APP_MAX + 1];
    nbt::gui::AppAnswer answer;
    nbt::gui::AppRequest aa = request("android-auto", 7, NBT_HOLD_HOLD);
    /* No request, or a peek alone: nothing. */
    CHECK(a.poll(now, NULL, false, who, answer) == 0 && answer == nbt::gui::AnswerNone);
    nbt::gui::AppRequest peek = request("android-auto", 7, NBT_HOLD_PEEK);
    CHECK(a.poll(now, &peek, false, who, answer) == 0 && !a.active());
    /* hold: the parent first, then the blank state; held once iDrive is there. */
    CHECK(a.poll(now, &aa, false, who, answer) == (PARENT | POLL) && a.active());
    a.focus(nbt::gui::HoldParent, 1, now + 30);
    now += nbt::gui::kHoldPollMs;
    CHECK(a.poll(now, &aa, false, who, answer) == (FOCUS | POLL));
    a.focus(nbt::gui::HoldParent, 0, now + 30);
    a.focus(nbt::gui::HoldBlank, 1, now + 40);
    now += nbt::gui::kHoldPollMs;
    CHECK(a.poll(now, &aa, false, who, answer) == POLL && answer == nbt::gui::AnswerHeld &&
          !strcmp(who, "android-auto"));
    now += nbt::gui::kHoldPollMs;
    CHECK(a.poll(now, &aa, false, who, answer) == POLL && answer == nbt::gui::AnswerNone);
    /* BACK: iDrive goes to the parent, the hold comes back at once. */
    a.focus(nbt::gui::HoldBlank, 0, now + 10);
    a.focus(nbt::gui::HoldParent, 1, now + 20);
    now += nbt::gui::kHoldPollMs;
    CHECK(a.poll(now, &aa, false, who, answer) == (FOCUS | POLL) && answer == nbt::gui::AnswerNone);
    a.focus(nbt::gui::HoldParent, 0, now + 30);
    a.focus(nbt::gui::HoldBlank, 1, now + 40);
    now += nbt::gui::kHoldPollMs;
    CHECK(a.poll(now, &aa, false, who, answer) == POLL);
    /* peek: the favourites bar; iDrive leaving meanwhile is not enforced nor aside. */
    peek.sequence = 8;
    a.focus(nbt::gui::HoldBlank, 0, now + 10);
    for (int i = 0; i < 8; ++i) {
        now += nbt::gui::kHoldPollMs;
        CHECK(a.poll(now, &peek, false, who, answer) == POLL && answer == nbt::gui::AnswerNone);
    }
    a.focus(nbt::gui::HoldBlank, 1, now + 10);
    /* MENU: iDrive leaves for its own screen: aside, and no re-hold. */
    aa.sequence = 9;
    now += nbt::gui::kHoldPollMs;
    CHECK(a.poll(now, &aa, false, who, answer) == POLL);
    a.focus(nbt::gui::HoldBlank, 0, now + 10);
    unsigned polls = 0;
    do {
        now += nbt::gui::kHoldPollMs;
        CHECK(a.poll(now, &aa, false, who, answer) == POLL && ++polls <= 3);
    } while (answer == nbt::gui::AnswerNone);
    CHECK(answer == nbt::gui::AnswerAside && !a.active() && polls >= 2);
    now += nbt::gui::kHoldPollMs;
    CHECK(a.poll(now, &aa, false, who, answer) == 0 && answer == nbt::gui::AnswerNone);
    /* A new request holds again; release releases. */
    aa.sequence = 10;
    CHECK(a.poll(now, &aa, false, who, answer) == (PARENT | POLL) && a.active());
    a.focus(nbt::gui::HoldParent, 1, now + 10);
    now += nbt::gui::kHoldPollMs;
    CHECK(a.poll(now, &aa, false, who, answer) == (FOCUS | POLL));
    nbt::gui::AppRequest release = request("android-auto", 11, NBT_HOLD_RELEASE);
    now += nbt::gui::kHoldPollMs;
    CHECK(a.poll(now, &release, false, who, answer) == nbt::gui::HoldRelease && !a.active());
    a.focus(nbt::gui::HoldParent, 0, now);
    /* A stale request (its host ended): released, without an answer. */
    aa.sequence = 12;
    CHECK(a.poll(now, &aa, false, who, answer) == (PARENT | POLL));
    a.focus(nbt::gui::HoldParent, 1, now + 10);
    now += nbt::gui::kHoldPollMs;
    CHECK(a.poll(now, NULL, false, who, answer) == nbt::gui::HoldRelease &&
          answer == nbt::gui::AnswerNone);
    a.focus(nbt::gui::HoldParent, 0, now);
    /* The manager's window takes it: aside, no release event. */
    aa.sequence = 13;
    CHECK(a.poll(now, &aa, false, who, answer) == (PARENT | POLL));
    now += nbt::gui::kHoldPollMs;
    CHECK(a.poll(now, &aa, true, who, answer) == 0 && answer == nbt::gui::AnswerAside &&
          !a.active());
    CHECK(a.poll(now, &aa, false, who, answer) == 0); /* told aside: waits for a new request */
    /* Another application takes it: aside for the first, hold for the second. */
    aa.sequence = 14;
    CHECK(a.poll(now, &aa, false, who, answer) == (PARENT | POLL));
    nbt::gui::AppRequest other = request("demo", 1, NBT_HOLD_HOLD);
    now += nbt::gui::kHoldPollMs;
    CHECK(a.poll(now, &other, false, who, answer) == (PARENT | POLL) &&
          answer == nbt::gui::AnswerAside && !strcmp(who, "android-auto") && a.active() &&
          !strcmp(a.app(), "demo"));
}

/* Holds an application until iDrive has ignored every focus event: what it was
 * told first, `ms` after its request, and nothing more, or none. */
static nbt::gui::AppAnswer unanswered(nbt::gui::AppHold &a, const nbt::gui::AppRequest &r,
                                      const nbt::gui::IdriveScreen &screen, unsigned &ms) {
    char who[NBT_HOLD_APP_MAX + 1];
    nbt::gui::AppAnswer answer = nbt::gui::AnswerNone;
    nbt::gui::AppAnswer first = nbt::gui::AnswerNone;
    for (unsigned at = 0; at <= 6000; at += nbt::gui::kHoldPollMs) {
        const unsigned actions = a.poll(now, &r, false, who, answer, &screen);
        CHECK(!(actions & SHOW)); /* the plugin has no window of its own to show */
        if (answer != nbt::gui::AnswerNone) {
            CHECK(!strcmp(who, r.app) && first == nbt::gui::AnswerNone);
            first = answer;
            ms = at;
        }
        now += nbt::gui::kHoldPollMs;
    }
    return first;
}

/* Back in the car (30 Dec 2026, 0.60.0): iDrive answered none of the focus
 * events of Android Auto's hold (its welcome screen or a popup on top). Its
 * picture was on the panel and moved, but it was never told `held`: no touch,
 * no key, until it was closed. It is held over iDrive's screen instead, as the
 * manager's own window has been since 0.35.3. */
static void test_application_hold_unanswered(void) {
    nbt::gui::AppHold a;
    char who[NBT_HOLD_APP_MAX + 1];
    nbt::gui::AppAnswer answer;
    unsigned ms = 0;
    nbt::gui::AppRequest aa = request("android-auto", 20, NBT_HOLD_HOLD);
    nbt::gui::IdriveScreen screen = {true, 595, 0};
    /* Its picture is up from its request on: its input soon after, not once every
     * try has failed (0.60.1: some 5 s). */
    CHECK(unanswered(a, aa, screen, ms) == nbt::gui::AnswerHeld && ms == nbt::gui::kAppInputMs);
    CHECK(a.active() && a.overIdrive());
    /* Told once; it stays for as long as iDrive's screen does. */
    for (int i = 0; i < 40; ++i) {
        now += nbt::gui::kHoldPollMs;
        CHECK(a.poll(now, &aa, false, who, answer, &screen) == POLL &&
              answer == nbt::gui::AnswerNone && a.overIdrive());
    }
    /* iDrive's favourites bar over it (`peek`): kept. */
    nbt::gui::AppRequest peek = request("android-auto", 21, NBT_HOLD_PEEK);
    now += nbt::gui::kHoldPollMs;
    CHECK(a.poll(now, &peek, false, who, answer, &screen) == POLL && a.overIdrive());
    aa.sequence = 22;
    /* MENU while iDrive is on its menu already: nothing changes there to see,
     * the key alone brings iDrive up, a second later. */
    now += nbt::gui::kHoldPollMs;
    screen.keyMs = now;
    CHECK(a.poll(now, &aa, false, who, answer, &screen) == POLL && answer == nbt::gui::AnswerNone);
    now += nbt::gui::kShowChangedMs;
    CHECK(a.poll(now, &aa, false, who, answer, &screen) == POLL &&
          answer == nbt::gui::AnswerAside && a.idriveTook() && !a.active() && !a.overIdrive());
    now += nbt::gui::kHoldPollMs;
    CHECK(a.poll(now, &aa, false, who, answer, &screen) == 0 && !a.idriveTook());
    /* iDrive's screen changes (a warning, NAV): aside. */
    aa.sequence = 23;
    CHECK(unanswered(a, aa, screen, ms) == nbt::gui::AnswerHeld);
    screen.context = 40;
    now += nbt::gui::kHoldPollMs;
    CHECK(a.poll(now, &aa, false, who, answer, &screen) == POLL && answer == nbt::gui::AnswerNone);
    now += nbt::gui::kShowChangedMs;
    CHECK(a.poll(now, &aa, false, who, answer, &screen) == POLL &&
          answer == nbt::gui::AnswerAside && a.idriveTook());
    /* The car switches on: from the welcome screen iDrive goes to its first
     * screen, which is no reason to leave. */
    aa.sequence = 24;
    screen.context = nbt::gui::kWelcomeScreen;
    CHECK(unanswered(a, aa, screen, ms) == nbt::gui::AnswerHeld);
    screen.context = 3;
    for (int i = 0; i < 12; ++i) {
        now += nbt::gui::kHoldPollMs;
        CHECK(a.poll(now, &aa, false, who, answer, &screen) == POLL &&
              answer == nbt::gui::AnswerNone);
    }
    /* Reverse gear, a camera, a call: aside at once (it comes back after). */
    screen.safe = false;
    now += nbt::gui::kHoldPollMs;
    CHECK(a.poll(now, &aa, false, who, answer, &screen) == POLL &&
          answer == nbt::gui::AnswerAside && a.idriveTook());
    /* Never over them: held once they have passed. */
    aa.sequence = 25;
    CHECK(unanswered(a, aa, screen, ms) == nbt::gui::AnswerNone && !a.overIdrive());
    screen.safe = true;
    CHECK(a.poll(now, &aa, false, who, answer, &screen) == POLL && answer == nbt::gui::AnswerHeld &&
          a.overIdrive());
    /* iDrive answers after all: the hold goes on as usual. */
    a.focus(nbt::gui::HoldParent, 1, now);
    now += nbt::gui::kHoldPollMs;
    CHECK(a.poll(now, &aa, false, who, answer, &screen) == (FOCUS | POLL) && !a.overIdrive());
    a.focus(nbt::gui::HoldParent, 0, now);
    a.focus(nbt::gui::HoldBlank, 1, now);
    now += nbt::gui::kHoldPollMs;
    CHECK(a.poll(now, &aa, false, who, answer, &screen) == POLL && answer == nbt::gui::AnswerHeld &&
          a.active());
    /* The application leaves by itself while over iDrive's screen: nothing is
     * asked of iDrive, which never left it. */
    a.focus(nbt::gui::HoldBlank, 0, now);
    a.reset();
    aa.sequence = 26;
    CHECK(unanswered(a, aa, screen, ms) == nbt::gui::AnswerHeld);
    nbt::gui::AppRequest release = request("android-auto", 27, NBT_HOLD_RELEASE);
    CHECK(a.poll(now, &release, false, who, answer, &screen) == 0 && !a.active() &&
          !a.overIdrive() && !a.idriveTook());
    /* The manager opens over it: aside, not iDrive's doing. */
    aa.sequence = 28;
    CHECK(unanswered(a, aa, screen, ms) == nbt::gui::AnswerHeld);
    CHECK(a.poll(now, &aa, true, who, answer, &screen) == 0 && answer == nbt::gui::AnswerAside &&
          !a.idriveTook() && !a.overIdrive());
}

/* An application's input comes with its picture, whatever iDrive answers (Android
 * Auto 0.4.0 to manager 0.60.0: only on iDrive's answer, a frozen picture
 * without one), and iDrive's answer, asked for on, still makes the usual hold. */
static void test_application_input_with_its_picture(void) {
    nbt::gui::AppHold a;
    char who[NBT_HOLD_APP_MAX + 1];
    nbt::gui::AppAnswer answer;
    nbt::gui::AppRequest aa = request("android-auto", 40, NBT_HOLD_HOLD);
    nbt::gui::IdriveScreen screen = {true, 595, 0};
    /* iDrive answers as usual: never over its screen. */
    CHECK(a.poll(now, &aa, false, who, answer, &screen) == (PARENT | POLL));
    a.focus(nbt::gui::HoldParent, 1, now + 50);
    now += nbt::gui::kHoldPollMs;
    CHECK(a.poll(now, &aa, false, who, answer, &screen) == (FOCUS | POLL) && !a.overIdrive());
    a.focus(nbt::gui::HoldParent, 0, now);
    a.focus(nbt::gui::HoldBlank, 1, now);
    now += nbt::gui::kHoldPollMs;
    CHECK(a.poll(now, &aa, false, who, answer, &screen) == POLL && answer == nbt::gui::AnswerHeld &&
          !a.overIdrive());
    /* Held once, then iDrive leaves (MENU, a warning): aside, never over that. */
    now += 5000;
    a.focus(nbt::gui::HoldBlank, 0, now);
    screen.context = 20;
    do {
        CHECK(a.poll(now, &aa, false, who, answer, &screen) == POLL && !a.overIdrive());
        now += nbt::gui::kHoldPollMs;
    } while (answer == nbt::gui::AnswerNone);
    CHECK(answer == nbt::gui::AnswerAside && !a.active());
    /* No answer: input after kAppInputMs, and iDrive is asked on. */
    unsigned tries = 0;
    aa.sequence = 41;
    const uint64_t asked = now;
    CHECK(a.poll(now, &aa, false, who, answer, &screen) == (PARENT | POLL));
    while (now - asked < 3000) {
        now += nbt::gui::kHoldPollMs;
        /* The hold's own events move iDrive, for longer than a change takes. */
        screen.context = now - asked < 1500 ? 20 : 595;
        tries += a.poll(now, &aa, false, who, answer, &screen) & nbt::gui::HoldReopen ? 1u : 0u;
        CHECK((answer == nbt::gui::AnswerHeld) == (now - asked == nbt::gui::kAppInputMs));
        CHECK(a.overIdrive() == (now - asked >= nbt::gui::kAppInputMs));
    }
    CHECK(tries == 3);
    /* The late answer: the usual hold. */
    a.focus(nbt::gui::HoldParent, 1, now);
    now += nbt::gui::kHoldPollMs;
    CHECK(a.poll(now, &aa, false, who, answer, &screen) == (FOCUS | POLL) && !a.overIdrive());
    a.focus(nbt::gui::HoldParent, 0, now);
    a.focus(nbt::gui::HoldBlank, 1, now);
    now += nbt::gui::kHoldPollMs;
    CHECK(a.poll(now, &aa, false, who, answer, &screen) == POLL && answer == nbt::gui::AnswerHeld &&
          a.active() && !a.overIdrive());
    /* iDrive off its welcome screen (a MENU press) only once it is asked no more:
     * its menu took the screen back from a handover under way. */
    a.reset();
    aa.sequence += 1;
    unsigned refusedMs = 0, lastTryMs = 0;
    for (unsigned ms = 0; ms < 6000; ms += nbt::gui::kHoldPollMs) {
        if (a.poll(now, &aa, false, who, answer, &screen) & nbt::gui::HoldReopen) {
            lastTryMs = ms;
        }
        refusedMs = a.refused() && !refusedMs ? ms : refusedMs;
        now += nbt::gui::kHoldPollMs;
    }
    CHECK(lastTryMs && refusedMs >= lastTryMs + 1000 && a.refused());
    /* iDrive hangs in a focus event: the application over its screen keeps its
     * input (no `aside`, no second `held`), iDrive is asked anew and may answer. */
    CHECK(a.stalled(now) && a.active() && a.overIdrive() && !a.refused());
    tries = 0;
    for (unsigned ms = 0; ms < 2000; ms += nbt::gui::kHoldPollMs) {
        now += nbt::gui::kHoldPollMs;
        tries += a.poll(now, &aa, false, who, answer, &screen) & nbt::gui::HoldReopen ? 1u : 0u;
        CHECK(answer == nbt::gui::AnswerNone && a.overIdrive());
    }
    CHECK(tries >= 1);
    a.focus(nbt::gui::HoldParent, 1, now);
    now += nbt::gui::kHoldPollMs;
    CHECK(a.poll(now, &aa, false, who, answer, &screen) == (FOCUS | POLL) && !a.overIdrive());
    /* Held by iDrive itself, a hang loses the hold, as before. */
    CHECK(!a.stalled(now));
    /* The driver's MENU, or a call, while iDrive is still being asked: aside. */
    for (int call = 0; call < 2; ++call) {
        a.reset();
        aa.sequence += 1;
        for (unsigned ms = 0; ms <= 750; ms += nbt::gui::kHoldPollMs) {
            (void)a.poll(now, &aa, false, who, answer, &screen);
            now += nbt::gui::kHoldPollMs;
        }
        CHECK(a.overIdrive());
        screen.safe = !call;
        screen.keyMs = call ? 0 : now;
        (void)a.poll(now, &aa, false, who, answer, &screen);
        if (!call) {
            CHECK(answer == nbt::gui::AnswerNone);
            now += nbt::gui::kShowChangedMs;
            (void)a.poll(now, &aa, false, who, answer, &screen);
        }
        CHECK(answer == nbt::gui::AnswerAside && a.idriveTook() && !a.active());
    }
}

/* iDrive refuses the parent's event while a popup of its own is on top, shown
 * or stuck: the plugin's own popup is raised as the second try, and the parent
 * asked for again from it (30 Dec 2026: refused for 250 s, until iDrive was
 * restarted; 0.60.1 showed the application over iDrive after some 5 s). */
static void test_hold_past_a_popup(void) {
    enum { POPUP = nbt::gui::HoldPopup, REOPEN = nbt::gui::HoldReopen };
    nbt::gui::AppHold a;
    char who[NBT_HOLD_APP_MAX + 1];
    nbt::gui::AppAnswer answer;
    nbt::gui::AppRequest aa = request("android-auto", 30, NBT_HOLD_HOLD);
    nbt::gui::IdriveScreen screen = {true, 595, 0, true};
    CHECK(a.poll(now, &aa, false, who, answer, &screen) == (PARENT | POLL) && !a.seeking());
    now += 999;
    CHECK(a.poll(now, &aa, false, who, answer, &screen) == POLL);
    now += 1;
    CHECK(a.poll(now, &aa, false, who, answer, &screen) == (POPUP | POLL) && a.seeking());
    /* iDrive takes the parent's event from the popup: held as usual, not over it. */
    a.focus(nbt::gui::HoldParent, 1, now + 200);
    CHECK(!a.seeking() && a.reached());
    now += nbt::gui::kHoldPollMs;
    CHECK(a.poll(now, &aa, false, who, answer, &screen) == (FOCUS | POLL));
    a.focus(nbt::gui::HoldParent, 0, now);
    a.focus(nbt::gui::HoldBlank, 1, now);
    now += nbt::gui::kHoldPollMs;
    CHECK(a.poll(now, &aa, false, who, answer, &screen) == POLL && answer == nbt::gui::AnswerHeld &&
          !a.overIdrive() && !a.seeking());
    /* Refused even so: once, then as before, its input there meanwhile. */
    a.reset();
    aa.sequence = 31;
    unsigned popups = 0, reopens = 0, helds = 0;
    for (unsigned ms = 0; ms < 5000; ms += nbt::gui::kHoldPollMs) {
        const unsigned actions = a.poll(now, &aa, false, who, answer, &screen);
        popups += actions & POPUP ? 1u : 0u;
        reopens += actions & REOPEN ? 1u : 0u;
        helds += answer == nbt::gui::AnswerHeld ? 1u : 0u;
        now += nbt::gui::kHoldPollMs;
    }
    CHECK(popups == 1 && reopens == 2 && helds == 1 && a.overIdrive());
    /* Never over the welcome screen, a camera, parking or a call. */
    a.reset();
    aa.sequence = 32;
    screen.popup = false;
    for (int i = 0; i < 16; ++i) {
        CHECK(!(a.poll(now, &aa, false, who, answer, &screen) & POPUP));
        now += nbt::gui::kHoldPollMs;
    }
    /* The manager's own hold: the same, once an opening. */
    nbt::gui::HmiHold h;
    for (int opening = 0; opening < 2; ++opening) {
        CHECK(h.entry(now, true) == (PARENT | POLL));
        h.mayPopup = true;
        CHECK(poll_after(&h, 1000, 1) == (POPUP | POLL) && h.seeking());
        CHECK(poll_after(&h, 1000, 1) == (REOPEN | POLL));
    }
    h.phase = nbt::gui::HoldSteppedAside;
    CHECK(!h.seeking());
}

/* The application lets go between the focus event and iDrive's answer: iDrive came
 * to the plugin's empty state and stayed there, black, until MENU. */
static void test_left_over(void) {
    nbt::gui::LeftOver l = nbt::gui::LeftOver();
    CHECK(!l.poll(1000, false) && !l.here());
    l.focus(nbt::gui::HoldParent, true);
    CHECK(l.here() && !l.poll(2100, true)); // held: for as long as that takes
    CHECK(!l.poll(60000, true) && !l.poll(60250, false) && !l.poll(60999, false));
    CHECK(!l.poll(61000, false));
    CHECK(l.poll(61250, false)); // let go for a second, and still there
    CHECK(!l.poll(61500, false) && l.poll(62250, false));
    l.focus(nbt::gui::HoldParent, false);
    CHECK(!l.poll(64000, false) && !l.here());
    /* The polls were slow while it was held: a second from the first one after. */
    l.focus(nbt::gui::HoldBlank, true);
    CHECK(!l.poll(65100, true) && !l.poll(68000, false) && !l.poll(68900, false));
    CHECK(l.poll(69000, false));
    l.focus(nbt::gui::HoldBlank, false);
    CHECK(!l.poll(69200, false));
    /* A release under way: iDrive leaves in time, nothing is sent. */
    l.focus(nbt::gui::HoldBlank, true);
    CHECK(!l.poll(70250, true) && !l.poll(70500, false));
    l.focus(nbt::gui::HoldBlank, false);
    CHECK(!l.poll(72000, false));
    /* Never without an end. */
    l.focus(nbt::gui::HoldBlank, true);
    unsigned sent = 0;
    for (uint64_t at = 80000; at < 100000; at += 250) {
        sent += l.poll(at, false) ? 1u : 0u;
    }
    CHECK(sent == nbt::gui::kLeftOverTries);
}

/* What becomes of that popup: never left for iDrive to show later. */
static void test_own_popup(void) {
    typedef nbt::gui::OwnPopup P;
    P p = P();
    CHECK(p.poll(1000, P::Unwanted) == P::Nothing);
    /* On top: the parent's event; iDrive removes the popup as it goes there. */
    p.raised(1000);
    CHECK(p.poll(1050, P::Seeking) == P::Nothing);
    CHECK(p.focus(true, 1100) == P::Open);
    CHECK(p.focus(false, 1200) == P::Nothing);
    CHECK(p.poll(3000, P::Reached) == P::Nothing);
    /* iDrive on the plugin's state before the popup's end is told: no close, which
     * would take it off that state. */
    p.raised(1000);
    CHECK(p.focus(true, 1100) == P::Open);
    CHECK(p.poll(1200, P::Reached) == P::Nothing);
    CHECK(p.focus(false, 1210) == P::Nothing && p.poll(4000, P::Reached) == P::Nothing);
    /* There before the popup is even told: the same (0.60.2 closed it, and the hold with it). */
    p.raised(1000);
    CHECK(p.poll(1250, P::Reached) == P::Nothing && p.focus(true, 1280) == P::Nothing);
    CHECK(p.focus(false, 1300) == P::Nothing && p.poll(4000, P::Reached) == P::Nothing);
    /* Not given to iDrive yet: its time has not started. */
    p.raised(1000);
    CHECK(p.poll(5000, P::Seeking, true) == P::Nothing);
    CHECK(p.poll(5000 + nbt::gui::kPopupWaitMs - 1, P::Seeking) == P::Nothing);
    CHECK(p.poll(5000 + nbt::gui::kPopupWaitMs, P::Seeking) == P::Close);
    /* Kept waiting under a screen of iDrive's: closed before the next try; one that
     * comes up all the same is closed at once. */
    p.raised(1000);
    CHECK(p.poll(1000 + nbt::gui::kPopupWaitMs - 1, P::Seeking) == P::Nothing);
    CHECK(p.poll(1000 + nbt::gui::kPopupWaitMs, P::Seeking) == P::Close);
    CHECK(p.poll(3000, P::Seeking) == P::Nothing);
    CHECK(p.focus(true, 9000) == P::Close && p.focus(false, 9100) == P::Nothing);
    /* Shown, and the parent's event refused even so. */
    p.raised(1000);
    CHECK(p.focus(true, 1100) == P::Open);
    CHECK(p.poll(1100 + nbt::gui::kPopupWaitMs, P::Seeking) == P::Close);
    /* The application gone, a call, reverse gear: closed at once, shown or not. */
    p.raised(1000);
    CHECK(p.poll(1100, P::Unwanted) == P::Close && p.poll(1200, P::Unwanted) == P::Nothing);
    p.raised(2000);
    CHECK(p.focus(true, 2100) == P::Open && p.poll(2200, P::Unwanted) == P::Close);
    /* iDrive went to the plugin's state without it: nothing to close under that. */
    p.raised(1000);
    CHECK(p.poll(3000, P::Reached) == P::Nothing);
}

/* BACK while an application holds iDrive: the manager opens when it lets go
 * with BACK down, once BACK is up. */
static void test_held_back(void) {
    typedef nbt::gui::HeldBack H;
    H back = H();
    CHECK(back.poll(1000, false, 1, 0) == H::Nothing); /* still held */
    CHECK(back.poll(1000, true, 0, 0) == H::Nothing);  /* let go, no BACK kept */
    CHECK(back.poll(1000, true, -1, 0) == H::Nothing); /* an older shim */
    CHECK(back.poll(5000, true, 0, 5000 - nbt::gui::kBackLeaveMs - 1) == H::Nothing);
    CHECK(back.poll(6000, true, 1, 0) == H::Wait);
    CHECK(back.poll(6250, false, 1, 0) == H::Wait);
    CHECK(back.poll(6500, false, 0, 6400) == H::Open && !back.leaveMs);
    CHECK(back.poll(6750, false, 0, 6400) == H::Nothing);
    CHECK(back.poll(9000, true, 0, 9000 - nbt::gui::kBackLeaveMs) == H::Open); /* just up */
    /* BACK never comes up: the manager opens all the same. */
    CHECK(back.poll(10000, true, 1, 0) == H::Wait);
    CHECK(back.poll(10000 + nbt::gui::kBackWaitMs - 1, false, 1, 0) == H::Wait);
    CHECK(back.poll(10000 + nbt::gui::kBackWaitMs, false, 1, 0) == H::Open);
}

/* The wire lines and files of bridge 1.6. */
static void test_bridge_files(void) {
    char line[NBT_HOLD_LINE_MAX + 1], app[NBT_HOLD_APP_MAX + 1], value[NBT_CDS_VALUE_MAX + 1];
    uint64_t ms = 0, seq = 0;
    nbt_hold_word word;
    nbt_hold_state state;
    CHECK(nbt_hold_request_format(42, NBT_HOLD_PEEK, line, sizeof(line)) == 8 &&
          !strcmp(line, "42 peek\n"));
    CHECK(!nbt_hold_request_parse(line, 8, &seq, &word) && seq == 42 && word == NBT_HOLD_PEEK);
    const char *badRequests[] = {"42 peek",
                                 "042 hold\n",
                                 "42 hold \n",
                                 "42  hold\n",
                                 "hold\n",
                                 "42 held\n",
                                 "18446744073709551616 hold\n"};
    for (unsigned i = 0; i < sizeof(badRequests) / sizeof(badRequests[0]); ++i) {
        CHECK(nbt_hold_request_parse(badRequests[i], strlen(badRequests[i]), &seq, &word));
    }
    CHECK(nbt_hold_request_parse("1 hold\n\0", 8, &seq, &word));
    CHECK(nbt_hold_relay_format(1000, 7, "android-auto", NBT_HOLD_HOLD, line, sizeof(line)) > 0 &&
          !strcmp(line, "1000 7 android-auto hold\n"));
    CHECK(!nbt_hold_relay_parse(line, strlen(line), &ms, &seq, app, &word) && ms == 1000 &&
          seq == 7 && !strcmp(app, "android-auto") && word == NBT_HOLD_HOLD);
    CHECK(nbt_hold_relay_format(1, 1, "../x", NBT_HOLD_HOLD, line, sizeof(line)) < 0);
    CHECK(nbt_hold_relay_parse("1 1 a/b hold\n", 13, &ms, &seq, app, &word));
    CHECK(nbt_hold_state_format(3, NBT_HOLD_ASIDE, line, sizeof(line)) > 0 &&
          !strcmp(line, "3 aside\n") && !nbt_hold_state_parse(line, 8, &seq, &state) &&
          state == NBT_HOLD_ASIDE);
    CHECK(nbt_cds_value_format(5, "{\"gear\":2}", line, sizeof(line)) > 0 &&
          !nbt_cds_value_parse(line, strlen(line), &seq, value) && seq == 5 &&
          !strcmp(value, "{\"gear\":2}"));
    CHECK(nbt_cds_value_parse("5 a\tb\n", 6, &seq, value) &&
          nbt_cds_value_format(1, "a\nb", line, sizeof(line)) < 0);
    unsigned short utf16[] = {'{', '"', 'a', '"', ':', '1', '}', 0}, wide[] = {'a', 0x263a, 0};
    CHECK(nbt::gui::carDataAscii(utf16, value) && !strcmp(value, "{\"a\":1}") &&
          !nbt::gui::carDataAscii(wide, value));

    /* Files in a private directory: relay, answer, records, freshness. */
    char dir[] = "/tmp/nbt-hold-files-XXXXXX";
    CHECK(mkdtemp(dir) != NULL);
    char relay[128], names[NBT_CDS_POLICY_MAX + 1], path[160], text[NBT_NET_POLICY_MAX + 1];
    snprintf(relay, sizeof(relay), "%s/nbt-bridge1-hmi", dir);
    nbt::gui::AppRequest r;
    CHECK(!nbt::gui::appHoldRelayWrite(relay, 10000, 3, "android-auto", NBT_HOLD_HOLD));
    CHECK(nbt::gui::appHoldRelayRead(relay, 10000 + NBT_HOLD_FRESH_MS, r) && r.sequence == 3 &&
          !strcmp(r.app, "android-auto") && r.word == NBT_HOLD_HOLD);
    CHECK(!nbt::gui::appHoldRelayRead(relay, 10001 + NBT_HOLD_FRESH_MS, r)); /* stale */
    CHECK(!nbt::gui::appHoldRelayRead(relay, 9999, r));                      /* from the future */
    CHECK(!nbt::gui::appHoldAnswerWrite(dir, "android-auto", 4, nbt::gui::AnswerHeld));
    CHECK(!nbt::gui::appHoldAnswerPath(dir, "android-auto", path, sizeof(path)) &&
          nbt::gui::shmemReadLine(path, line, sizeof(line)) == 7 && !memcmp(line, "4 held\n", 7));
    CHECK(nbt::gui::appHoldAnswerWrite(dir, "a/b", 4, nbt::gui::AnswerHeld) == -1);
    CHECK(
        !nbt::gui::carDataWantWrite(dir, "android-auto", 20000, "driving.gear,sensors.PDCStatus"));
    CHECK(nbt::gui::carDataWantWrite(dir, "android-auto", 20000, "gear") == -1);
    CHECK(!nbt::gui::carDataWantPath(dir, "android-auto", path, sizeof(path)) &&
          nbt::gui::carDataWantRead(path, 21000, names) &&
          !strcmp(names, "driving.gear,sensors.PDCStatus") &&
          !nbt::gui::carDataWantRead(path, 20001 + NBT_HOLD_FRESH_MS, names));
    CHECK(nbt::gui::carDataWantEntry("nbt-bridge1-android-auto.want") &&
          !nbt::gui::carDataWantEntry("nbt-bridge1-cds-driving.gear") &&
          !nbt::gui::carDataWantEntry("nbt-bridge1-a.b.want") &&
          !nbt::gui::carDataWantEntry(".want"));
    CHECK(!nbt::gui::carDataValuePath(dir, "driving.gear", path, sizeof(path)) &&
          strstr(path, "/nbt-bridge1-cds-driving.gear") &&
          nbt::gui::carDataValuePath(dir, "../x", path, sizeof(path)) == -1);
    CHECK(!nbt::gui::netRecordWrite(dir, "android-auto", 30000, "tcp:5277@uap0"));
    CHECK(!nbt::gui::netRecordWrite(dir, "demo", 30000, "tcp:5277@uap0+wfd0"));
    CHECK(!nbt::gui::appRecordPath(dir, "demo", "net", path, sizeof(path)) &&
          nbt::gui::appRecordRead(path, 30000, text, sizeof(text)) &&
          !strcmp(text, "tcp:5277@uap0+wfd0"));
    char command[64];
    snprintf(command, sizeof(command), "rm -rf %s", dir);
    CHECK(system(command) == 0);
}

/* The App shortcut record (shortcut_record.hpp): parsed strictly, due once. */
static void test_shortcut_record(void) {
    nbt::gui::ShortcutRecord r;
    CHECK(nbt::gui::shortcutRecordParse("12 open\n", 8, r) && r.word == nbt::gui::ShortcutOpen &&
          r.ms == 12 && !r.app[0]);
    CHECK(nbt::gui::shortcutRecordParse("5 start android-auto\n", 21, r) &&
          r.word == nbt::gui::ShortcutStart && !strcmp(r.app, "android-auto"));
    CHECK(nbt::gui::shortcutRecordParse("5 taken\n", 8, r) && r.word == nbt::gui::ShortcutTaken);
    const char *bad[] = {"12 open",         "012 open\n",   "12 opened\n", "12 start\n",
                         "12 start ../x\n", "12 start A\n", "x open\n",    "12  open\n"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        CHECK(!nbt::gui::shortcutRecordParse(bad[i], strlen(bad[i]), r));
    }
    char text[96];
    r.word = nbt::gui::ShortcutStart;
    r.ms = 7;
    strcpy(r.app, "pcsx");
    CHECK(nbt::gui::shortcutRecordFormat(r, text, sizeof(text)) == 13 &&
          !strcmp(text, "7 start pcsx\n"));
    CHECK(nbt::gui::shortcutRecordDue(r, 7, 7 + nbt::gui::kShortcutFreshMs) &&
          !nbt::gui::shortcutRecordDue(r, 8, 9) && /* before the press */
          !nbt::gui::shortcutRecordDue(r, 0, 8 + nbt::gui::kShortcutFreshMs));
    r.word = nbt::gui::ShortcutTaken;
    CHECK(!nbt::gui::shortcutRecordDue(r, 0, 8));
    strcpy(r.app, "../x");
    r.word = nbt::gui::ShortcutStart;
    CHECK(nbt::gui::shortcutRecordFormat(r, text, sizeof(text)) == -1);
}

int main(void) {
    test_shortcut_record();
    test_back_is_held_and_exit_releases();
    test_hard_key_steps_aside();
    test_bluetooth_media_focus();
    test_refused_focus_and_failed_start();
    test_phone_open();
    test_phone_show();
    test_phone_show_number_key();
    test_signal_file();
    test_liveness();
    test_shmem_hardening();
    test_application_hold();
    test_application_hold_unanswered();
    test_application_input_with_its_picture();
    test_hold_past_a_popup();
    test_own_popup();
    test_left_over();
    test_held_back();
    test_bridge_files();
    return 0;
}
