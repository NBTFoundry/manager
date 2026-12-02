// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PLUGIN_PHONE_RUNTIME_HPP
#define NBT_PLUGIN_PHONE_RUNTIME_HPP
#include "framework.hpp"
#include "nbt/gui/hmi_hold.hpp"
#include "nbt/gui/phone_popup.hpp"
#include "nbt/gui/phone_wake.hpp"
#include "phone_display.hpp"
namespace nbt {
namespace plugin {
/* What a poll asks of the plugin: open the manager for the phone; send away a
 * manager it opened that iDrive never let on the panel; show the manager over
 * iDrive's welcome screen without iDrive's hold (nbt/gui/phone_popup.hpp), or
 * send that one aside. */
enum PhoneStep { PhoneNothing, PhoneOpen, PhoneGiveUp, PhoneShowBare, PhoneAside };
struct PhoneRuntime {
    bmw::PluginApp *app;
    uint64_t boot, nextSample, nextDoor, speedMs, contextMs, openingMs, doorHealthyMs;
    bool guardReset, shimChecked, autostartAsked;
    unsigned speed;
    int context;   // iDrive's visible context, -1 unknown (for the log)
    int gear, pdc; // driving.gear, sensors.PDCStatus; -1 unknown
    bool speedKnown, contextSafe, opening;
    gui::PhonePopup popup; // the "App Manager" popup and the phone's event sent from it
    gui::PhoneBare bare;   // the manager over iDrive's welcome screen, not yet held
    gui::PhoneWake request;
    PhoneDisplayProbe display;
    void start(bmw::PluginApp *instance, uint64_t now);
    void stop();
    /* Every 10 s while no door is live and the manager is closed; a claim of
     * the door's start budget (gui::kDoorStartsPath) for each. */
    bool doorDue(uint64_t now, bool running);
    /* Once, 60 s after iDrive started: the capture shim's check (--shim-check). */
    bool shimCheckDue(uint64_t now);
    /* Once per boot, 25 s after iDrive started (after the door's job): the
     * applications set to start with the car (--autostart). */
    bool autostartDue(uint64_t now);
    /* Once a second, every 100 ms while probing, every 250 ms while a hold
     * runs. `hold`, `running`: the manager's hold and whether its GUI runs.
     * Opening raises the popup before PhoneOpen; the phone's event goes out
     * once the popup has iDrive's focus (nbt/gui/phone_popup.hpp). */
    PhoneStep poll(uint64_t now, const gui::HmiHold &hold, bool running);
    bool probing() const {
        return display.fd >= 0;
    }
    void openFailed();
    /* Sends what the popup asks for (gui::PhonePopup::Action bits). */
    void popupSend(unsigned actions);
    /* Before the app's onInit, with the plugin's other handlers. */
    void addHandlers(bmw::PluginApp *instance);
    static bool onPopupFocus(void *, const bmw::Parcel &);
    void answer(gui::PhoneWake &wake, gui::PhoneWakeState state, const char *why);
    static bool onSpeed(void *, const bmw::BasicString<unsigned short> &);
    static bool onContext(void *, const bmw::BasicString<unsigned short> &);
    static bool onGear(void *, const bmw::BasicString<unsigned short> &);
    static bool onPdc(void *, const bmw::BasicString<unsigned short> &);
    void carValue(const bmw::BasicString<unsigned short> &value, const char *key, int &into);
    struct Watch {
        const char *name;
        bool (*handler)(void *, const bmw::BasicString<unsigned short> &);
    };
    enum { kWatched = 4 };
    static const Watch kWatch[kWatched];
};
} // namespace plugin
} // namespace nbt
#endif
