// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_GUI_PHONE_POPUP_HPP
#define NBT_GUI_PHONE_POPUP_HPP

#include <stdint.h>

namespace nbt {
namespace gui {

/* The plugin's "App Manager" popup while it opens for the phone (event 53,
 * state 18 in plugin/NbtManager.xml), and the phone's focus event (54) sent
 * from it. Host-testable: the plugin sends what poll() asks for.
 *
 * Car, 0.18.3, iDrive on its welcome screen: the popup was asked for at
 * 71.4 s and iDrive kept it back, and refused event 54 three times, until the
 * driver pressed MENU at 73.9 s. The popup then had focus within 0.1 s, event
 * 54 sent 0.45 s later was taken, iDrive removed the popup itself (focus 0)
 * and opened the manager's states. The plugin then closed the popup all the
 * same, and iDrive left the manager's states 0.6 s later: the manager stepped
 * aside a second after it showed. So:
 *  - event 54 goes out only while the popup has iDrive's focus;
 *  - the popup is never closed once iDrive is on the manager's states;
 *  - it is closed when the open ends without the manager, and only while it
 *    is on the screen (one iDrive held back is closed when it comes up). */
static const unsigned kPopupSettleMs = 250; // focus taken, before the first event 54
static const unsigned kPopupRetryMs = 1000;
static const unsigned kPopupTries = 4;

struct PhonePopup {
    enum Action { None = 0, Raise = 1, Close = 2, PhoneEvent = 4 };

    bool asked;       // raised, not settled since
    bool shown;       // has iDrive's focus now
    bool seen;        // had it since it was raised
    unsigned tries;   // event 54 sent since it last took focus
    uint64_t sinceMs; // focus taken, or event 54 last sent

    void reset() {
        asked = shown = seen = false;
        tries = 0;
        sinceMs = 0;
    }
    /* Opening for the phone starts: raise the popup. */
    unsigned raise() {
        asked = true;
        shown = seen = false;
        tries = 0;
        return Raise;
    }
    /* iDrive's focus callback for the popup's state. */
    void focus(bool focused, uint64_t now) {
        if (!asked) {
            return;
        }
        shown = focused;
        if (focused) {
            seen = true;
            tries = 0;
            sinceMs = now;
        }
    }
    /* `opening`: the phone's open still runs. `reached`: iDrive is on the
     * manager's states (the parent or the blank one). */
    unsigned poll(uint64_t now, bool opening, bool reached) {
        if (!asked) {
            return None;
        }
        if (reached) {
            asked = shown = false; // iDrive removed it on its way there
            return None;
        }
        if (!opening) {
            if (shown) {
                asked = shown = false;
                return Close;
            }
            asked = !seen; // dismissed by the driver, or still held back by iDrive
            return None;
        }
        if (!shown || tries >= kPopupTries || now < sinceMs ||
            now - sinceMs < (tries ? kPopupRetryMs : kPopupSettleMs)) {
            return None;
        }
        ++tries;
        sinceMs = now;
        return PhoneEvent;
    }
};

} // namespace gui
} // namespace nbt

#endif
