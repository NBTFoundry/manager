// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_GUI_LEFT_OVER_HPP
#define NBT_GUI_LEFT_OVER_HPP

#include "nbt/gui/hmi_hold.hpp"

#include <stdint.h>

namespace nbt {
namespace gui {

/* iDrive on one of the plugin's states, an empty screen, with nobody left who
 * wants it there: an application let go, or was told aside, between the focus
 * event and iDrive's late answer (simulator, 30 Dec 2026: black until MENU). It
 * is sent back to a screen of its own, again when that event was lost.
 * Host-testable; zero-initialized. */
static const unsigned kLeftOverMs = 1000; // a release under way takes less
static const unsigned kLeftOverTries = 5;

struct LeftOver {
    bool blank;
    bool parent;
    bool idle; // nobody wants iDrive here, since sinceMs at the earliest
    unsigned sent;
    uint64_t sinceMs;

    void focus(HoldState state, bool focused) {
        (state == HoldParent ? parent : blank) = focused;
    }
    bool here() const {
        return blank || parent;
    }
    /* At each of the plugin's polls; true: the release event is due. */
    bool poll(uint64_t now, bool wanted) {
        if (wanted || !here()) {
            sent = 0;
            idle = false;
            return false;
        }
        if (!idle) { // the polls before may be long ago
            idle = true;
            sinceMs = now;
        }
        if (now < sinceMs || now - sinceMs < kLeftOverMs || sent >= kLeftOverTries) {
            return false;
        }
        sinceMs = now;
        ++sent;
        return true;
    }
};

} // namespace gui
} // namespace nbt

#endif
