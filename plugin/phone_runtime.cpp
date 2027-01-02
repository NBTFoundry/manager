// SPDX-License-Identifier: MPL-2.0
#include "phone_runtime.hpp"

#include "car_data.hpp"
#include "hmi_key.hpp"
#include "launcher_spawn.hpp"
#include "nbt/log.h"
#include "nbt/time_limits.h"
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
 * (focus_events.cpp). */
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
void PhoneRuntime::start(bmw::PluginApp *instance, uint64_t now) {
    app = instance;
    boot = now;
    nextSample = now;
    nextDoor = now + 15000;
    speedKnown = contextSafe = opening = false;
    bare.reset();
    call[0] = call[1] = false;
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
    (void)gui::screenInfoRead(NULL, screen);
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
        now - live.when <= NBT_DOOR_LIVE_MS) {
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
                             const char *heldApp, uint64_t pressMs) {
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
        bare.poll(now, (opening && !kKeysReachIdrive) || hold.unanswered, ready,
                  hold.parent || hold.blank, safe, context, pressMs);
    if (over == gui::PhoneShow::Show) {
        if (hold.unanswered) {
            nbt_logf(
                "hold: iDrive answered none of the entry's focus events; shown over its screen");
        }
        shownOver(context); // plugin/hmi_key.hpp
        return PhoneShowBare;
    }
    if (over != gui::PhoneShow::None) {
        nbt_logf("phone wake: %s (screen %d, gear %d, PDC %d)",
                 over == gui::PhoneShow::Held ? "iDrive holds the manager now"
                 : bare.byKey ? "a number key ran in iDrive on the same screen; the manager aside"
                              : "iDrive needs its screen; the manager aside",
                 context, gear, pdc);
        if (over == gui::PhoneShow::Aside) {
            return PhoneAside;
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
        } else if (now < openingMs || now - openingMs > NBT_PHONE_OPEN_MS) {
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
    bool screenSafe = contextSafe;
    uint64_t screenMs = contextMs;
#if defined(NBT_PLUGIN_ORIGINAL_NBT)
    // NBT's iDrive has no hmi.graphicalContext (it answers with nothing readable): the
    // windows below decide.
    if (context < 0) {
        screenSafe = true;
        screenMs = now;
    }
#endif
    const gui::PhoneWakeState gate = gui::phoneWakeRule(
        enabled(), speedKnown, speed, speedMs, true, screenSafe && !parking, screenMs, shown, now);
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
#if defined(NBT_PLUGIN_ORIGINAL_NBT)
    // No LayerManager on the original NBT: the launcher reads WalServer's windows
    // (--screen-check), and over the camera or a video the phone hears busy at once, as on
    // NBT Evo, iDrive never held. A table it could not read leaves it to the manager's own
    // show(), which refuses the same windows. Reverse gear and park assist were refused above.
    bool started = false;
    if (display.fd < 0) {
        started = display.start(now);
    }
    const int alone = started ? -1 : display.fd >= 0 ? display.poll(now) : 1;
    if (alone > 0 && display.why) {
        nbt_logf("phone wake: the screen's windows not checked: %s", display.why);
    }
#else
    if (!heldApp && display.fd < 0) {
        if (display.start(now)) {
            return PhoneNothing;
        }
        answer(wake, gui::WakeBusy, "no display probe");
        return PhoneNothing;
    }
    const int alone = heldApp ? 1 : display.poll(now);
#endif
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
    nbt_logf("phone wake: opening the manager (screen %d%s%s)", context, heldApp ? ", over " : "",
             heldApp ? heldApp : "");
    return PhoneOpen;
}
void returnApp(const char *app) {
    const int fd = gui::privateRecordOpen(gui::kReturnAppPath, true);
    const size_t length = strlen(app);
    const bool written = fd >= 0 && pwrite(fd, app, length, 0) == static_cast<ssize_t>(length) &&
                         !ftruncate(fd, static_cast<off_t>(length));
    if (fd >= 0) {
        close(fd);
    }
    nbt_logf("%s asked to come back%s", app, written ? "" : " (record not written)");
    if (written) {
        (void)spawnLauncher("--return-app", false);
    }
}
void PhoneRuntime::openFailed() {
    if (opening) {
        answer(request, gui::WakeBusy, "the launcher did not start");
        opening = false;
    }
}
} // namespace plugin
} // namespace nbt
