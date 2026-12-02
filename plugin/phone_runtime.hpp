// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PLUGIN_PHONE_RUNTIME_HPP
#define NBT_PLUGIN_PHONE_RUNTIME_HPP
#include "framework.hpp"
#include "nbt/bridge_hold.h"
#include "nbt/gui/hmi_hold.hpp"
#include "nbt/gui/phone_show.hpp"
#include "nbt/gui/phone_wake.hpp"
#include "phone_display.hpp"
namespace nbt {
namespace plugin {
/* What a poll asks of the plugin: open the manager for the phone; send away a
 * manager it opened that never got on the panel; show the manager's window over
 * iDrive's screen without a hold (nbt/gui/phone_show.hpp), or send it aside;
 * bring a running manager in front of the application it handed the panel to
 * (gui::SignalFront); ask the application the manager opened over to come
 * back (launcher --return-app) once the manager closed. */
enum PhoneStep {
    PhoneNothing,
    PhoneOpen,
    PhoneGiveUp,
    PhoneShowBare,
    PhoneAside,
    PhoneFront,
    PhoneReturnApp
};
struct PhoneRuntime {
    bmw::PluginApp *app;
    uint64_t boot, nextSample, nextDoor, speedMs, contextMs, openingMs, doorHealthyMs;
    bool guardReset, shimChecked, autostartAsked;
    unsigned speed;
    int context;   // iDrive's visible context, -1 unknown (for the log)
    int gear, pdc; // driving.gear, sensors.PDCStatus; -1 unknown
    bool speedKnown, contextSafe, opening;
    gui::PhoneShow bare; // the manager's window over iDrive's screen, without a hold
    // The application of ours on the panel when the phone opened the manager
    // over it (its hold), "" if none; `overSeen`: the manager's hold since.
    char overApp[NBT_HOLD_APP_MAX + 1];
    bool overSeen;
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
     * `heldApp`: the application of ours holding iDrive (its window on the
     * panel), else NULL. */
    PhoneStep poll(uint64_t now, const gui::HmiHold &hold, bool running, const char *heldApp);
    bool probing() const {
        return display.fd >= 0;
    }
    void openFailed();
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
/* The manager opened over `app` has closed: the launcher's --return-app asks
 * it to come back (its host's show). Clears `app`. */
void returnApp(char *app);
} // namespace plugin
} // namespace nbt
#endif
