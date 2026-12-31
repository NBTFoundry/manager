// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_GUI_OWN_POPUP_HPP
#define NBT_GUI_OWN_POPUP_HPP

#include <stdint.h>

namespace nbt {
namespace gui {

/* The plugin's own popup as the way past a refusal: iDrive takes no focus event
 * while a popup of its own is on top, shown or stuck, but does while the topmost
 * one is a plugin's (docs/head-unit-interfaces.md, "Focus and popup events").
 * A hold iDrive did not answer (HmiHold, HoldPopup) raises it; once it has the
 * focus the parent state is asked for again, and iDrive removes the popup as it
 * goes there. iDrive may keep the popup waiting under a screen of its own and
 * show it whenever that one closes: it is closed when it has not come, or not
 * helped, in time, and whenever nobody wants it. Host-testable;
 * zero-initialized. */
static const unsigned kPopupWaitMs = 900; // before the hold's next try, a second later

struct OwnPopup {
    enum Step { Nothing, Open, Close };
    /* What the holds make of iDrive at a poll: none seeks it, one does, or iDrive
     * is on the plugin's states (where a popup iDrive removed must not be closed
     * again: iDrive would leave them, car, 0.18.3). */
    enum Need { Unwanted, Seeking, Reached };

    bool asked;   // raised, neither shown nor closed yet
    bool focused; // on top
    Need need;
    uint64_t sinceMs; // raised, or on top, since

    void raised(uint64_t now) {
        asked = true;
        need = Seeking;
        sinceMs = now;
    }
    /* Its focus, from iDrive. On the plugin's states already, the event that led there takes
     * the popup away, maybe before a close would reach iDrive (poll() ends one that stays). */
    Step focus(bool on, uint64_t now) {
        const bool wanted = on && asked && need == Seeking;
        asked = false;
        focused = on;
        sinceMs = now;
        return wanted ? Open : on && need != Reached ? Close : Nothing;
    }
    /* At each of the plugin's polls, before the holds' own. `queued`: its event has not gone to
     * iDrive yet, which is still busy with the one before; its time starts when it does. */
    Step poll(uint64_t now, Need what, bool queued = false) {
        need = what;
        if (asked && queued) {
            sinceMs = now;
        }
        if (!asked && !focused) {
            return Nothing;
        }
        const bool late = now >= sinceMs && now - sinceMs >= kPopupWaitMs;
        if (!late && what != Unwanted) {
            return Nothing;
        }
        const bool gone = what == Reached && !focused;
        asked = focused = false;
        return gone ? Nothing : Close;
    }
};

} // namespace gui
} // namespace nbt

#endif
