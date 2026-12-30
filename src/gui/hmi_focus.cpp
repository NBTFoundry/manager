// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/brief_aside.hpp"
#include "nbt/gui/hmi_hold.hpp"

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
    return hold.tries >= 2 ? HoldReopen : HoldToParent;
}

unsigned finish(HmiHold &hold) {
    hold.phase = HoldIdle;
    return hold.blank || hold.parent ? HoldRelease : 0;
}

// Kept aside for a short display (nbt/gui/brief_aside.hpp): iDrive giving the
// blank state back resumes the application; a key or the car, a context not
// listed for kBriefOtherMs, or kBriefAsideMs ends the keep with the aside as
// before (the GUI closes). The car first: with reverse or a call, no resume and
// no hold, even when iDrive gives the blank or the parent state back.
unsigned keptPoll(HmiHold &hold, uint64_t now, BriefHint brief) {
    if (brief == BriefCar) {
        hold.kept = false;
        return HoldAside | HoldPoll;
    }
    if (hold.blank) {
        hold.phase = HoldOpen;
        hold.kept = false;
        hold.shown = true;
        return HoldResume | HoldPoll;
    }
    // iDrive restored our parent instead (app_return.hpp's parent return): hold
    // on the blank state again, whose focus resumes. Once per parent focus.
    if (hold.parent && hold.parentMs > hold.keptMs && hold.parentMs > hold.focusMs) {
        return focusAgain(hold, now) | HoldPoll;
    }
    if (brief == BriefOther) {
        hold.otherMs = hold.otherMs ? hold.otherMs : now;
    } else if (brief == BriefShort) {
        hold.otherMs = 0;
    }
    if (brief == BriefDriver || (now >= hold.keptMs && now - hold.keptMs >= kBriefAsideMs) ||
        (hold.otherMs && now >= hold.otherMs && now - hold.otherMs >= kBriefOtherMs)) {
        hold.kept = false;
        return HoldAside | HoldPoll;
    }
    return HoldPoll;
}

} // namespace

HmiHold::HmiHold()
    : phase(HoldIdle), startedMs(0), focusMs(0), leftMs(0), parentMs(0), tries(0), blank(false),
      parent(false), seen(false), shown(false), phone(false), unanswered(false), kept(false),
      keptMs(0), otherMs(0) {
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
    unanswered = false;
    kept = false; // the driver or the phone opened the manager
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

unsigned HmiHold::poll(uint64_t now, bool running, HoldInterruption interruption, BriefHint brief) {
    // A clock read before the last stamp is no time yet (car, 0.18.2: read just
    // before the phone's entry, it wrapped and ended that hold before any retry).
    const uint64_t last = focusMs > leftMs ? focusMs : leftMs;
    now = now > last ? now : last;
    switch (phase) {
    case HoldIdle:
        return 0;
    case HoldSteppedAside:
        if (running) {
            if (kept) {
                return keptPoll(*this, now, brief);
            }
            return HoldPoll;
        }
        phase = HoldIdle;
        kept = false;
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
            kept = brief == BriefShort; // a listed short display (brief_aside.hpp)
            keptMs = now;
            otherMs = 0;
            return (kept ? HoldKeepAside : HoldAside) | HoldPoll;
        }
        return HoldPoll;
    }
    // iDrive reached the parent since the last event: hold on the blank state now.
    const bool parentNew = parent && parentMs >= focusMs;
    if (!parentNew && (now - focusMs < (seen ? kHoldPollMs : 1000u) || tries >= kHoldTries)) {
        if (tries >= kHoldTries && !seen && !parent && !phone && phase == HoldOpen &&
            now - focusMs >= 1000u) {
            unanswered = true; // the last try had its second too: show without a hold
        }
        return HoldPoll;
    }
    return focusAgain(*this, now) | HoldPoll;
}

} // namespace gui
} // namespace nbt
