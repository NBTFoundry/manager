// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/hmi_hold.hpp"
#include "nbt/time_limits.h"

namespace nbt {
namespace gui {
namespace {

// iDrive takes event 50 (state 14) only while its parent 15 is on top (dev28), so the
// parent comes first. After the car starts iDrive ignores 52 from its restored menu
// (car, 0.5.3: 53 s): from the second try on, back to the entry's list first.
unsigned focusAgain(HmiHold &hold, uint64_t now) {
    if (hold.phone && !hold.parent && !hold.blank) {
        return 0; // shown without a hold (phone_show.hpp)
    }
    ++hold.tries;
    hold.focusMs = now;
    if (hold.parent || hold.blank) {
        return HoldFocus;
    }
    if (hold.tries < 2) {
        return HoldToParent;
    }
    // A popup of iDrive's on top, shown or stuck (car, 30 Dec 2026: 250 s of it, until
    // iDrive was restarted), refuses 51 and 52 alike: the plugin's own goes over it first.
    if (hold.mayPopup && !hold.popupAsked) {
        hold.popupAsked = true;
        return HoldPopup;
    }
    return HoldReopen;
}

unsigned finish(HmiHold &hold) {
    hold.phase = HoldIdle;
    return hold.blank || hold.parent ? HoldRelease : 0;
}

} // namespace

HmiHold::HmiHold()
    : phase(HoldIdle), startedMs(0), focusMs(0), leftMs(0), parentMs(0), tries(0), blank(false),
      parent(false), seen(false), shown(false), phone(false), unanswered(false), mayPopup(false),
      popupAsked(false) {
}

unsigned HmiHold::entry(uint64_t now, bool running, bool fromPhone) {
    unsigned actions = HoldPoll;
    if (phase == HoldStarting) {
    } else if (running) {
        phase = HoldOpen;
    } else {
        phase = HoldStarting;
        startedMs = now;
        actions |= HoldSpawn;
    }
    seen = blank;
    shown = false;     // the GUI shows once iDrive is held on the blank state (poll)
    phone = fromPhone; // iDrive may show any screen: see focusAgain
    unanswered = popupAsked = false;
    tries = 0;
    focusMs = now;
    return actions | focusAgain(*this, now);
}

void HmiHold::focus(HoldState state, bool focused, uint64_t now) {
    if (focused) {
        unanswered = false; // iDrive answers: the hold goes on as usual
    }
    if (state == HoldParent) {
        if (focused && !parent) {
            parentMs = now;
        }
        parent = focused;
        return;
    }
    if (focused && !blank) {
        seen = true;
        tries = 0;
    }
    if (!focused && blank) {
        leftMs = now;
    }
    blank = focused;
}

unsigned HmiHold::poll(uint64_t now, bool running, HoldInterruption interruption) {
    // A clock read before the last stamp is no time yet (car, 0.18.2: read just
    // before the phone's entry, it wrapped and ended that hold before any retry).
    const uint64_t last = focusMs > leftMs ? focusMs : leftMs;
    now = now > last ? now : last;
    switch (phase) {
    case HoldIdle:
        return 0;
    case HoldSteppedAside:
        if (running) {
            return HoldPoll;
        }
        phase = HoldIdle;
        return 0;
    case HoldStarting:
        if (running) {
            phase = HoldOpen;
        } else if (now - startedMs >= kHoldStartMs) {
            return finish(*this);
        }
        break;
    case HoldOpen:
        if (!running) {
            return finish(*this);
        }
        break;
    }
    if (blank) {
        // Knob, touch and the camera's focus change now reach this inert
        // state, not iDrive's menus: only from here may the GUI cover iDrive.
        if (phase == HoldOpen && !shown) {
            shown = true;
            return HoldShow | HoldPoll;
        }
        return HoldPoll;
    }
    if (seen && !parent) {
        if (phase == HoldOpen && interruption != HoldYield) {
            if (shown) {
                shown = false;
                return HoldPause | HoldPoll;
            }
            if (interruption == HoldRecover && focusMs < leftMs) {
                focusMs = now;
                return HoldToParent | HoldPoll;
            }
            return HoldPoll;
        }
        if (phase == HoldOpen && now - leftMs >= 2u * kHoldPollMs) {
            phase = HoldSteppedAside;
            shown = false;
            return HoldAside | HoldPoll;
        }
        return HoldPoll;
    }
    // iDrive reached the parent since the last event: hold on the blank state now.
    const bool parentNew = parent && parentMs >= focusMs;
    if (!parentNew &&
        (now - focusMs < (seen ? kHoldPollMs : NBT_HOLD_RETRY_MS) || tries >= kHoldTries)) {
        if (tries >= kHoldTries && !seen && !parent && !phone && phase == HoldOpen &&
            now - focusMs >= NBT_HOLD_RETRY_MS) {
            unanswered = true; // the last try had its second too: show without a hold
        }
        return HoldPoll;
    }
    return focusAgain(*this, now) | HoldPoll;
}

} // namespace gui
} // namespace nbt
