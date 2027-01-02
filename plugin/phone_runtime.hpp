// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PLUGIN_PHONE_RUNTIME_HPP
#define NBT_PLUGIN_PHONE_RUNTIME_HPP
#include "framework.hpp"
#include "nbt/bridge_hold.h"
#include "nbt/gui/focus_loss.hpp"
#include "nbt/gui/hmi_hold.hpp"
#include "nbt/gui/phone_show.hpp"
#include "nbt/gui/phone_wake.hpp"
#include "nbt/platform/unit.hpp"
#include "phone_display.hpp"
namespace nbt {
namespace plugin {
/* What a poll asks of the plugin: open the manager for the phone; send away a
 * manager it opened that never got on the panel; show the manager's window over
 * iDrive's screen without a hold (nbt/gui/phone_show.hpp), or send it aside;
 * bring a running manager in front of the application it handed the panel to
 * (gui::SignalFront). An application the manager opens over comes back once
 * it closed (nbt/gui/app_return.hpp). */
enum PhoneStep { PhoneNothing, PhoneOpen, PhoneGiveUp, PhoneShowBare, PhoneAside, PhoneFront };
/* Where the keys reach iDrive too (platform::keysReachIdrive()), a manager opened for the phone
 * holds iDrive as the entry's does (nbt/gui/hmi_hold.hpp). One shown over iDrive's screen moved
 * that screen with the knob, unseen; it still is when iDrive answers none of the hold's focus
 * events. */
struct PhoneRuntime {
    bmw::PluginApp *app;
    uint64_t boot, nextSample, nextDoor, speedMs, contextMs, openingMs, doorHealthyMs;
    bool guardReset, shimChecked, autostartAsked;
    unsigned speed;
    int context;   // iDrive's visible context, -1 unknown (for the log)
    int gear, pdc; // driving.gear, sensors.PDCStatus; -1 unknown
    bool call[2];  // communication.callStatus0/1: a call on that line
    bool speedKnown, contextSafe, opening;
    gui::PhoneShow bare; // the manager's window over iDrive's screen, without a hold
    gui::PhoneWake request;
    gui::ScreenInfo screen; // `context`'s layout, title and application type (the log)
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
     * `heldApp`: the application of ours holding iDrive (its window on the
     * panel), else NULL. `pressMs`: the last number key press iDrive got
     * (gui::PhoneShow), 0 none. */
    PhoneStep poll(uint64_t now, const gui::HmiHold &hold, bool running, const char *heldApp,
                   uint64_t pressMs);
    bool probing() const {
        return display.fd >= 0;
    }
    void openFailed();
    /* The car needs iDrive's screen: reverse gear, park assist, a camera view
     * or a call (gui::AppReturn waits for it to pass). */
    bool carNeedsScreen() const;
    /* iDrive's screen, for an application shown over it (gui::AppHold); `keyMs`:
     * the last key that chose one; `manager`: App Manager's window is on the panel,
     * and an application chosen there waits for it alone. */
    gui::IdriveScreen under(uint64_t keyMs, bool manager = false) const {
        const bool safe = !carNeedsScreen();
        // NBT's iDrive shows no popup of the plugin's (simulator); EntryNav2's is not tried.
        const bool popup =
            !platform::keysReachIdrive() && safe && context >= 0 && context != gui::kWelcomeScreen;
        const bool view =
            !manager && (gui::phoneParking(gear, pdc) || (context >= 0 && !contextSafe));
        return gui::IdriveScreen(safe, context, keyMs, popup, view);
    }
    /* Why, for the log ("reverse or park assist", "a camera or pairing screen",
     * "a call"), else NULL. */
    const char *screenNeed() const;
    void answer(gui::PhoneWake &wake, gui::PhoneWakeState state, const char *why);
    static bool onSpeed(void *, const bmw::BasicString<unsigned short> &);
    static bool onContext(void *, const bmw::BasicString<unsigned short> &);
    static bool onGear(void *, const bmw::BasicString<unsigned short> &);
    static bool onPdc(void *, const bmw::BasicString<unsigned short> &);
    static bool onCall0(void *, const bmw::BasicString<unsigned short> &);
    static bool onCall1(void *, const bmw::BasicString<unsigned short> &);
    void callValue(const bmw::BasicString<unsigned short> &value, unsigned line);
    void carValue(const bmw::BasicString<unsigned short> &value, const char *key, int &into);
    struct Watch {
        const char *name;
        bool (*handler)(void *, const bmw::BasicString<unsigned short> &);
    };
    enum { kWatched = 6 };
    static const Watch kWatch[kWatched];
};
/* An application holding iDrive itself comes back (gui::AppReturn): the
 * launcher's --return-app asks its host to show it. */
void returnApp(const char *app);
} // namespace plugin
} // namespace nbt
#endif
