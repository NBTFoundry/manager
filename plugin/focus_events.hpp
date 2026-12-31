// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PLUGIN_FOCUS_EVENTS_HPP
#define NBT_PLUGIN_FOCUS_EVENTS_HPP

namespace bmw {
class PluginApp;
}

namespace nbt {
namespace plugin {

const unsigned kHoldEvent = 50;    // to the blank state 14 (NbtManager.xml)
const unsigned kReleaseEvent = 51; // back to the list holding the entry
const unsigned kOpenEvent = 52;    // to the parent state 15
const unsigned kPopupEvent = 53;   // the popup state 18, on any screen (hold_popup_poll.hpp)
const unsigned kPhoneEvent = 54;   // to the parent state 15, from the popup (phone_runtime.cpp)
// Added to kPopupEvent for focusEvent: close the popup (triggerEvent with Parcel(false)).
const unsigned kPopupClose = 0x10000u;

// The NBT's iDrive refuses each focusEvent after ten uses until it restarts: its NbtManager.xml
// declares 50, 51 and 52 this many times (make_resources.py), used in turn: 1000 uses, one per
// opening and one per return to the manager or an application. 20 turns ran out after some 175
// openings (the simulator, 47 minutes): MENU no longer led from an application to iDrive.
const unsigned kFocusTurns = 100;
const unsigned kFocusTurnStep = 100;

// iDrive focus events (50 hold, 51 release, 52 open), sent from the plugin's
// own sender thread (nbt/gui/focus_sender.hpp) so that the plugin's iDrive
// thread never waits on iDrive. An event that has not returned after 3 s is
// logged with a snapshot of the HMI's threads, again at 10 s.
void startFocusEvents(bmw::PluginApp *app);
void stopFocusEvents();
void focusEvent(bmw::PluginApp *app, unsigned event);
// True while `event` waits for iDrive to be done with the one before.
bool focusQueued(unsigned event);
// True while an event has been in iDrive for 3 s or more.
bool focusStuck();
// The events a hold's actions ask for (nbt/gui/hmi_hold.hpp HoldAction):
// reopen = 51 then 52, popup = 53, open = 52, hold = 50, release = 51, in that order.
void holdFocusEvents(bmw::PluginApp *app, unsigned actions);
// " spawn reopen (list, then open) open hold release aside show" for the log.
struct HoldActionsText {
    explicit HoldActionsText(unsigned actions);
    char text[96];
};

} // namespace plugin
} // namespace nbt

#endif
