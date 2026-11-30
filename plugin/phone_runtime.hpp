// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PLUGIN_PHONE_RUNTIME_HPP
#define NBT_PLUGIN_PHONE_RUNTIME_HPP
#include "framework.hpp"
#include "nbt/gui/phone_wake.hpp"
#include "phone_display.hpp"
namespace nbt {
namespace plugin {
/* What a poll asks of the plugin: open the manager for the phone, or send away
 * a manager it opened that iDrive never let on the panel. */
enum PhoneStep { PhoneNothing, PhoneOpen, PhoneGiveUp };
struct PhoneRuntime {
    bmw::PluginApp *app;
    uint64_t boot, nextSample, nextDoor, speedMs, contextMs, openingMs, doorHealthyMs;
    bool guardReset, shimChecked, autostartAsked;
    unsigned speed;
    int context; // iDrive's visible context, -1 unknown (for the log)
    bool speedKnown, contextSafe, opening;
    gui::PhoneWake request;
    PhoneDisplayProbe display;
    void start(bmw::PluginApp *instance, uint64_t now);
    void stop();
    bool doorDue(uint64_t now);
    /* Once, 60 s after iDrive started: the capture shim's check (--shim-check). */
    bool shimCheckDue(uint64_t now);
    /* Once per boot, 25 s after iDrive started (after the door's job): the
     * applications set to start with the car (--autostart). */
    bool autostartDue(uint64_t now);
    /* Once a second. `shown`: the manager is on the panel, iDrive held. */
    PhoneStep poll(uint64_t now, bool shown);
    void openFailed();
    void answer(gui::PhoneWake &wake, gui::PhoneWakeState state, const char *why);
    static bool onSpeed(void *, const bmw::BasicString<unsigned short> &);
    static bool onContext(void *, const bmw::BasicString<unsigned short> &);
};
} // namespace plugin
} // namespace nbt
#endif
