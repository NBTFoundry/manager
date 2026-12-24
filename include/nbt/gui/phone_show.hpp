// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_GUI_PHONE_SHOW_HPP
#define NBT_GUI_PHONE_SHOW_HPP

#include <stdint.h>

namespace nbt {
namespace gui {

/* Opening for a paired phone: the manager's window goes on the panel in place
 * of iDrive's screen as soon as the GUI runs. iDrive is asked for nothing: no
 * focus event, no popup. The capture shim keeps the controller's keys from
 * iDrive and the GUI takes touch while its window is shown, as for any
 * opening, and iDrive stays on the screen it showed. Closing the manager puts
 * that screen back as it was: Back and MENU return the driver to it.
 *
 * Up to 0.18.6 the plugin asked iDrive to move to the manager's states (a
 * popup, then a focus event from it). iDrive refuses such a move while its
 * welcome screen or one of its popups is on top, and each attempt broke on
 * another detail in the car. The entry's opening still holds iDrive
 * (hmi_hold.hpp); a phone's never needs to. An entry's opening that iDrive
 * never answered (HmiHold::unanswered) shows this way too. On NBT and
 * EntryNav2, where no shim keeps the keys from iDrive, a phone's opening holds
 * iDrive as the entry's does and comes here only unanswered
 * (plugin/phone_runtime.hpp, kKeysReachIdrive).
 *
 * Without that hold iDrive does not tell the manager when it needs its
 * screen; the plugin watches instead: a camera view, reverse gear or park
 * assist (`safe` false), or iDrive's visible screen changing (a call, NAV,
 * a warning, its own popups) for kShowChangedMs, sends the manager aside.
 * The car switching on is no such change: from the welcome screen iDrive
 * shows its first screen, which becomes the one watched. Over the welcome
 * screen the plugin hands iDrive a MENU press for that (plugin/hmi_key.hpp):
 * iDrive keeps it until a key, and Bluetooth waits for it. Host-testable. */
static const int kWelcomeScreen = 1171; // CHmiWelcomeActivity's state (NBTevo_Y21432J)
static const unsigned kShowChangedMs = 1000;

struct PhoneShow {
    enum Action { None = 0, Show = 1, Held = 2, Aside = 3 };

    bool on;     // the manager's window is on the panel without a hold
    int screen;  // iDrive's screen under it
    int changed; // another screen seen since changedMs, else -1
    uint64_t changedMs;

    void reset() {
        on = false;
        screen = changed = -1;
        changedMs = 0;
    }
    /* `opening`: the phone's open runs. `ready`: the GUI runs, its hold is
     * open. `reached`: iDrive is on the manager's states already (an
     * application of ours held it): the hold shows the window. `safe`: no
     * camera view, reverse gear or park assist. `context`: iDrive's visible
     * screen, -1 unknown. */
    Action poll(uint64_t now, bool opening, bool ready, bool reached, bool safe, int context) {
        if (!on) {
            if (opening && ready && !reached && safe) {
                on = true;
                screen = context;
                changed = -1;
                return Show;
            }
            return None;
        }
        if (reached) {
            on = false;
            return Held;
        }
        if (!ready) {
            on = false; // the manager closed
            return None;
        }
        if (!safe) {
            on = false;
            return Aside;
        }
        if (context < 0 || context == screen) {
            changed = -1;
            return None;
        }
        if (screen < 0) {
            screen = context; // first known
            return None;
        }
        if (context != changed) {
            changed = context;
            changedMs = now;
            return None;
        }
        if (now < changedMs || now - changedMs < kShowChangedMs) {
            return None;
        }
        if (screen == kWelcomeScreen) {
            screen = context; // the car switched on
            changed = -1;
            return None;
        }
        on = false;
        return Aside;
    }
};

} // namespace gui
} // namespace nbt

#endif
