// SPDX-License-Identifier: MPL-2.0
#include "phone_runtime.hpp"
#include "car_data.hpp"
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
bool ascii(const bmw::BasicString<unsigned short> &value, char *out, size_t size) {
    const unsigned short *p = value.data();
    if (!p) {
        return false;
    }
    for (size_t i = 0; i < size; ++i) {
        if (p[i] > 126 || (p[i] && p[i] < 32)) {
            return false;
        }
        out[i] = static_cast<char>(p[i]);
        if (!p[i]) {
            return true;
        }
    }
    return false;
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
void PhoneRuntime::start(bmw::PluginApp *instance, uint64_t now) {
    app = instance;
    boot = now;
    nextSample = now;
    nextDoor = now + 15000;
    speedKnown = contextSafe = opening = false;
    speedMs = contextMs = doorHealthyMs = 0;
    guardReset = shimChecked = autostartAsked = false;
    display.fd = -1;
    display.pid = 0;
    display.used = 0;
    context = -1;
    bmw::BasicString<char> speedName("driving.speedActual"), contextName("hmi.graphicalContext");
    bmw::CdsDelegate speedHandler = {this, &PhoneRuntime::onSpeed};
    bmw::CdsDelegate contextHandler = {this, &PhoneRuntime::onContext};
    app->cdsAddPropertyChangedEventHandler(speedName, 0, speedHandler);
    app->cdsAddPropertyChangedEventHandler(contextName, 0, contextHandler);
}
void PhoneRuntime::stop() {
    if (!app) {
        return;
    }
    display.stop();
    bmw::BasicString<char> speedName("driving.speedActual"), contextName("hmi.graphicalContext");
    app->cdsRemovePropertyChangedEventHandler(speedName);
    app->cdsRemovePropertyChangedEventHandler(contextName);
    app = NULL;
}
bool PhoneRuntime::onSpeed(void *self, const bmw::BasicString<unsigned short> &value) {
    PhoneRuntime &runtime = *static_cast<PhoneRuntime *>(self);
    CarData::offer("driving.speedActual", value);
    char text[65];
    unsigned speed = 0;
    if (!ascii(value, text, sizeof(text)) || !gui::phoneSpeed(text, speed)) {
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
    const bool read = ascii(value, text, sizeof(text));
    runtime.contextSafe = read && gui::phoneContextSafe(text);
    if (!read || !gui::phoneContextRead(text, runtime.context)) {
        runtime.context = -1;
    }
    runtime.contextMs = clockMs();
    return true;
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
bool PhoneRuntime::doorDue(uint64_t now) {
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
            guardReset = gui::phoneDoorReset("/dev/shmem/nbt-manager.door-starts");
        }
        return false;
    }
    doorHealthyMs = 0;
    guardReset = false;
    return gui::phoneDoorClaim("/dev/shmem/nbt-manager.door-starts");
}
void PhoneRuntime::answer(gui::PhoneWake &wake, gui::PhoneWakeState state, const char *why) {
    wake.state = state;
    (void)gui::phoneWakeWrite(gui::kPhoneWakePath, wake);
    nbt_logf("phone wake %s: %s (speed %u%s, screen %d)", gui::phoneWakeName(state), why,
             speedKnown ? speed : 0u, speedKnown ? "" : " unknown", context);
}
PhoneStep PhoneRuntime::poll(uint64_t now, bool shown) {
    if (!app) {
        return PhoneNothing;
    }
    if (now >= nextSample) {
        (void)nbt_log_open_path(NBT_LOG_PATH, "plugin");
        bmw::BasicString<char> speedName("driving.speedActual"),
            contextName("hmi.graphicalContext");
        bmw::CdsDelegate speedHandler = {this, &PhoneRuntime::onSpeed},
                         contextHandler = {this, &PhoneRuntime::onContext};
        app->cdsGetPropertyAsync(speedName, speedHandler);
        app->cdsGetPropertyAsync(contextName, contextHandler);
        nextSample = now + 1000;
    }
    if (opening) {
        // Open for the phone only once the manager is on the panel: before,
        // a confirmation it asks for would wait unseen.
        if (shown) {
            answer(request, gui::WakeOpen, "the manager is shown");
            opening = false;
        } else if (now < openingMs || now - openingMs > kOpeningMs) {
            answer(request, gui::WakeBusy, "iDrive did not take the manager's screen");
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
    const gui::PhoneWakeState gate = gui::phoneWakeRule(enabled(), speedKnown, speed, speedMs, true,
                                                        contextSafe, contextMs, shown, now);
    if (gate != gui::WakeOpening) {
        answer(wake, gate,
               gate == gui::WakeOff      ? "Open from phone is off"
               : gate == gui::WakeOpen   ? "already shown"
               : gate == gui::WakeMoving ? "not stopped"
                                         : "iDrive's screen");
        return PhoneNothing;
    }
    if (display.fd < 0) {
        if (display.start(now)) {
            return PhoneNothing;
        }
        answer(wake, gui::WakeBusy, "no display probe");
        return PhoneNothing;
    }
    const int alone = display.poll(now);
    if (alone < 0) {
        return PhoneNothing;
    }
    if (!alone) {
        answer(wake, gui::WakeBusy, "another surface on the panel");
        return PhoneNothing;
    }
    request = wake;
    opening = true;
    openingMs = now;
    nbt_logf("phone wake: opening the manager (screen %d)", context);
    return PhoneOpen;
}
void PhoneRuntime::openFailed() {
    if (opening) {
        answer(request, gui::WakeBusy, "the launcher did not start");
        opening = false;
    }
}
} // namespace plugin
} // namespace nbt
