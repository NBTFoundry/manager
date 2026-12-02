// SPDX-License-Identifier: MPL-2.0
#include "phone_runtime.hpp"
#include "car_data.hpp"
#include "launcher_spawn.hpp"
#include "nbt/log.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
namespace nbt {
namespace plugin {
namespace {
/* Opening from the phone was off from dev48 to 0.13.x: in dev47 iDrive froze
 * once after a wake (unlogged). Focus events then went out from iDrive's own
 * thread, which waits for iDrive with no timeout; they go out from the
 * plugin's sender thread now, and an unanswered one drops the hold after 3 s
 * (focus_events.cpp). How long a wake may take before the phone hears busy and
 * a manager that never got the screen is sent away: */
const uint64_t kOpeningMs = 20000;
uint64_t clockMs() {
    struct timespec ts;
    return clock_gettime(CLOCK_MONOTONIC, &ts) ? 0
                                               : static_cast<uint64_t>(ts.tv_sec) * 1000 +
                                                     static_cast<uint64_t>(ts.tv_nsec) / 1000000;
}
/* On unless the driver switched it off (Settings, Open from phone): no file is
 * on, "off" is off, and a file the manager would not have written is off. */
bool enabled() {
    const char path[] = "/var/opt/nbt-manager/state/manager/phone-open";
    int flags = O_RDONLY | O_NONBLOCK;
#ifdef O_NOFOLLOW
    flags |= O_NOFOLLOW;
#endif
    const int fd = open(path, flags);
    if (fd < 0) {
        return errno == ENOENT;
    }
    struct stat st;
    char text[5] = {};
    const bool owned = !fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_uid == geteuid() &&
                       st.st_nlink == 1 && !(st.st_mode & 0077);
    const ssize_t n = owned ? read(fd, text, sizeof(text)) : -1;
    close(fd);
    return n == 3 && !memcmp(text, "on\n", 3);
}
} // namespace
/* Car data the phone's rule reads: subscribed, and asked for once a second. */
const PhoneRuntime::Watch PhoneRuntime::kWatch[PhoneRuntime::kWatched] = {
    {"driving.speedActual", &PhoneRuntime::onSpeed},
    {"hmi.graphicalContext", &PhoneRuntime::onContext},
    {"driving.gear", &PhoneRuntime::onGear},
    {"sensors.PDCStatus", &PhoneRuntime::onPdc},
};
void PhoneRuntime::start(bmw::PluginApp *instance, uint64_t now) {
    app = instance;
    boot = now;
    nextSample = now;
    nextDoor = now + 15000;
    speedKnown = contextSafe = opening = false;
    bare.reset();
    overApp[0] = 0;
    overSeen = false;
    speedMs = contextMs = doorHealthyMs = 0;
    guardReset = shimChecked = autostartAsked = false;
    display.fd = -1;
    display.pid = 0;
    display.used = 0;
    display.otherCount = 0;
    display.otherNext = -1;
    display.blocking = 0;
    display.why = NULL;
    context = gear = pdc = -1;
    for (unsigned i = 0; i < kWatched; ++i) {
        bmw::BasicString<char> name(kWatch[i].name);
        bmw::CdsDelegate handler = {this, kWatch[i].handler};
        app->cdsAddPropertyChangedEventHandler(name, 0, handler);
    }
}
void PhoneRuntime::stop() {
    if (!app) {
        return;
    }
    display.stop();
    for (unsigned i = 0; i < kWatched; ++i) {
        bmw::BasicString<char> name(kWatch[i].name);
        app->cdsRemovePropertyChangedEventHandler(name);
    }
    app = NULL;
}
bool PhoneRuntime::onSpeed(void *self, const bmw::BasicString<unsigned short> &value) {
    PhoneRuntime &runtime = *static_cast<PhoneRuntime *>(self);
    CarData::offer("driving.speedActual", value);
    char text[65];
    unsigned speed = 0;
    if (!gui::phoneCarText(value.data(), text, sizeof(text)) || !gui::phoneSpeed(text, speed)) {
        runtime.speedKnown = false;
        return true;
    }
    if (!runtime.speedKnown || speed != runtime.speed) {
        nbt_logf("phone wake speed %u", speed);
    }
    runtime.speed = speed;
    runtime.speedKnown = true;
    runtime.speedMs = clockMs();
    return true;
}
bool PhoneRuntime::onContext(void *self, const bmw::BasicString<unsigned short> &value) {
    PhoneRuntime &runtime = *static_cast<PhoneRuntime *>(self);
    CarData::offer("hmi.graphicalContext", value);
    char text[2049];
    const bool read = gui::phoneCarText(value.data(), text, sizeof(text));
    runtime.contextSafe = read && gui::phoneContextSafe(text);
    if (!read || !gui::phoneContextRead(text, runtime.context)) {
        runtime.context = -1;
    }
    runtime.contextMs = clockMs();
    return true;
}
bool PhoneRuntime::onGear(void *self, const bmw::BasicString<unsigned short> &value) {
    CarData::offer("driving.gear", value);
    static_cast<PhoneRuntime *>(self)->carValue(value, "gear",
                                                static_cast<PhoneRuntime *>(self)->gear);
    return true;
}
bool PhoneRuntime::onPdc(void *self, const bmw::BasicString<unsigned short> &value) {
    CarData::offer("sensors.PDCStatus", value);
    static_cast<PhoneRuntime *>(self)->carValue(value, "PDCStatus",
                                                static_cast<PhoneRuntime *>(self)->pdc);
    return true;
}
void PhoneRuntime::carValue(const bmw::BasicString<unsigned short> &value, const char *key,
                            int &into) {
    char text[65];
    unsigned number = 0;
    const int was = into;
    into =
        gui::phoneCarText(value.data(), text, sizeof(text)) && gui::phoneCarValue(text, key, number)
            ? static_cast<int>(number)
            : -1;
    if (into != was) {
        nbt_logf("phone wake %s %d", key, into);
    }
}
bool PhoneRuntime::shimCheckDue(uint64_t now) {
    if (!app || shimChecked || now < boot || now - boot < 60000) {
        return false;
    }
    shimChecked = true;
    return true;
}
bool PhoneRuntime::autostartDue(uint64_t now) {
    if (!app || autostartAsked || now < boot || now - boot < 25000) {
        return false;
    }
    autostartAsked = true;
    return gui::bootOnceClaim(gui::kAutostartBootPath);
}
bool PhoneRuntime::doorDue(uint64_t now, bool running) {
    if (!app || now < boot || now < nextDoor) {
        return false;
    }
    nextDoor = now + 10000;
    gui::PhoneWake live;
    if (gui::phoneWakeRead(gui::kDoorLivePath, live) && now >= live.when &&
        now - live.when <= 4000) {
        if (!doorHealthyMs) {
            doorHealthyMs = now;
        }
        if (!guardReset && now >= doorHealthyMs && now - doorHealthyMs >= 60000) {
            guardReset = gui::phoneDoorReset(gui::kDoorStartsPath);
        }
        return false;
    }
    doorHealthyMs = 0;
    guardReset = false;
    // An open manager's worker answers phones, and its lock would refuse the door.
    return !running && gui::phoneDoorClaim(gui::kDoorStartsPath);
}
void PhoneRuntime::answer(gui::PhoneWake &wake, gui::PhoneWakeState state, const char *why) {
    wake.state = state;
    (void)gui::phoneWakeWrite(gui::kPhoneWakePath, wake);
    nbt_logf("phone wake %s: %s (speed %u%s, screen %d, gear %d, PDC %d)",
             gui::phoneWakeName(state), why, speedKnown ? speed : 0u, speedKnown ? "" : " unknown",
             context, gear, pdc);
}
PhoneStep PhoneRuntime::poll(uint64_t now, const gui::HmiHold &hold, bool running,
                             const char *heldApp) {
    if (!app) {
        return PhoneNothing;
    }
    const bool ready = running && hold.phase == gui::HoldOpen;
    const bool shown = ready && hold.shown;
    const bool parking = gui::phoneParking(gear, pdc);
    // A camera view known, reverse or park assist; an unreadable value is no
    // camera (the wake's gate wanted a safe one before opening).
    const bool safe = !parking && (contextSafe || context < 0);
    const gui::PhoneShow::Action over =
        bare.poll(now, opening, ready, hold.parent || hold.blank, safe, context);
    if (over == gui::PhoneShow::Show) {
        nbt_logf("phone wake: the manager shown over iDrive's screen %d, iDrive left there",
                 context);
        return PhoneShowBare;
    }
    if (over != gui::PhoneShow::None) {
        nbt_logf("phone wake: %s (screen %d, gear %d, PDC %d)",
                 over == gui::PhoneShow::Held ? "iDrive holds the manager now"
                                              : "iDrive needs its screen; the manager aside",
                 context, gear, pdc);
        if (over == gui::PhoneShow::Aside) {
            overApp[0] = 0; // iDrive's screen first (a camera): no application asked back
            return PhoneAside;
        }
    }
    if (overApp[0]) {
        // The manager opened over an application of ours: once it has closed
        // (or never came), that application is asked to come back.
        overSeen = overSeen || hold.phase != gui::HoldIdle;
        if (overSeen && !opening && hold.phase == gui::HoldIdle && !running) {
            if (safe) {
                return PhoneReturnApp; // the plugin takes overApp
            }
            overApp[0] = 0; // a camera view or reverse took the screen: not asked back
        }
    }
    if (now >= nextSample) {
        (void)nbt_log_open_path(NBT_LOG_PATH, "plugin");
        for (unsigned i = 0; i < kWatched; ++i) {
            bmw::BasicString<char> name(kWatch[i].name);
            bmw::CdsDelegate handler = {this, kWatch[i].handler};
            app->cdsGetPropertyAsync(name, handler);
        }
        nextSample = now + 1000;
    }
    if (opening) {
        // Open for the phone only once the manager is on the panel: before,
        // a confirmation it asks for would wait unseen.
        if (shown) {
            answer(request, gui::WakeOpen, "the manager is shown");
            opening = false;
        } else if (now < openingMs || now - openingMs > kOpeningMs) {
            answer(request, gui::WakeBusy, "the manager did not get the screen");
            opening = false;
            return PhoneGiveUp;
        }
        return PhoneNothing;
    }
    gui::PhoneWake wake;
    if (gui::phoneWakeRead(gui::kPhoneWakePath, wake) && wake.state == gui::WakeOpen && !shown) {
        wake.state = gui::WakeBusy; // the manager has gone since: a repeated wake hears busy
        (void)gui::phoneWakeWrite(gui::kPhoneWakePath, wake);
    }
    if (!gui::phoneWakeRead(gui::kPhoneWakePath, wake) || wake.state != gui::WakeOpening ||
        now < wake.when || now - wake.when > 5000) {
        display.reset();
        return PhoneNothing;
    }
    const gui::PhoneWakeState gate =
        gui::phoneWakeRule(enabled(), speedKnown, speed, speedMs, true, contextSafe && !parking,
                           contextMs, shown, now);
    if (gate != gui::WakeOpening) {
        answer(wake, gate,
               gate == gui::WakeOff      ? "Open from phone is off"
               : gate == gui::WakeOpen   ? "already shown; in front of any application"
               : gate == gui::WakeMoving ? "not stopped"
               : parking                 ? "reverse gear or park assist"
                                         : "iDrive's screen");
        return gate == gui::WakeOpen ? PhoneFront : PhoneNothing;
    }
    // Another surface on the panel: Android Auto from elsewhere, a camera. One
    // of our applications holding iDrive is no obstacle: the manager opens
    // over it and gives it the panel back when it closes.
    if (!heldApp && display.fd < 0) {
        if (display.start(now)) {
            return PhoneNothing;
        }
        answer(wake, gui::WakeBusy, "no display probe");
        return PhoneNothing;
    }
    const int alone = heldApp ? 1 : display.poll(now);
    if (alone < 0) {
        return PhoneNothing;
    }
    if (!alone) {
        char why[48];
        if (display.blocking) {
            snprintf(why, sizeof(why), "surface %d shown on the panel", display.blocking);
        } else {
            snprintf(why, sizeof(why), "%s", display.why ? display.why : "the panel is busy");
        }
        answer(wake, gui::WakeBusy, why);
        return PhoneNothing;
    }
    display.reset();
    request = wake;
    opening = true;
    openingMs = now;
    snprintf(overApp, sizeof(overApp), "%s", heldApp ? heldApp : "");
    overSeen = false;
    nbt_logf("phone wake: opening the manager (screen %d%s%s)", context, heldApp ? ", over " : "",
             heldApp ? heldApp : "");
    return PhoneOpen;
}
void returnApp(char *app) {
    const int fd = gui::privateRecordOpen(gui::kReturnAppPath, true);
    const size_t length = strlen(app);
    const bool written = fd >= 0 && pwrite(fd, app, length, 0) == static_cast<ssize_t>(length) &&
                         !ftruncate(fd, static_cast<off_t>(length));
    if (fd >= 0) {
        close(fd);
    }
    nbt_logf("phone: the manager closed; %s asked to come back%s", app,
             written ? "" : " (record not written)");
    if (written) {
        (void)spawnLauncher("--return-app", false);
    }
    app[0] = 0;
}
void PhoneRuntime::openFailed() {
    if (opening) {
        answer(request, gui::WakeBusy, "the launcher did not start");
        opening = false;
    }
}
} // namespace plugin
} // namespace nbt
