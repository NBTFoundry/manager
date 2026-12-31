// SPDX-License-Identifier: MPL-2.0
/* The plugin's polls of a hold, its own popup and an application's return, as built for the
 * car, over a scripted iDrive (what its events do: docs/head-unit-interfaces.md). */
#include "../plugin/app_hold_poll.hpp"
#include "../plugin/app_return_poll.hpp"
#include "../plugin/focus_events.hpp"
#include "../plugin/framework.hpp"
#include "../plugin/hmi_key.hpp"
#include "../plugin/hold_popup_poll.hpp"
#include "../plugin/launcher_spawn.hpp"
#include "../plugin/plugin_life.hpp"
#include "../plugin/shortcut.hpp"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        if (!(condition)) {                                                                        \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition);          \
            exit(1);                                                                               \
        }                                                                                          \
    } while (0)

using namespace nbt;

namespace {

uint64_t now = 0;
char events[1024]; // sent, in order
bool popupQueued = false;
bmw::ActionDelegate popupFocus;
char returned[64];

bmw::PluginApp *const app = reinterpret_cast<bmw::PluginApp *>(&now); // never looked into

void popupIs(bool on) {
    popupFocus.stub(popupFocus.object, bmw::Parcel(on));
}
bool opens() {
    return true;
}

} // namespace

// What these files use of iDrive and of the plugin's others.
bmw::Parcel::Parcel(bool value) {
    storage_[0] = value;
}
bmw::Parcel::~Parcel() {
}
void bmw::Parcel::readBool(bool &value) const {
    value = storage_[0] != 0;
}
namespace nbt {
namespace plugin {
uint64_t nowMs() {
    return now;
}
void logError(const char *, int) {
}
void addHandler(bmw::PluginApp *owner, unsigned, unsigned,
                bool (*handler)(void *, const bmw::Parcel &)) {
    popupFocus.object = owner;
    popupFocus.stub = handler;
}
void focusEvent(bmw::PluginApp *, unsigned event) {
    const char *name = event == kPopupEvent                   ? "popup "
                       : event == (kPopupEvent | kPopupClose) ? "close "
                       : event == kOpenEvent                  ? "open "
                                                              : "? ";
    CHECK(strlen(events) + strlen(name) < sizeof(events));
    strcat(events, name);
}
bool focusQueued(unsigned event) {
    return event == kPopupEvent && popupQueued;
}
bool focusStuck() {
    return false;
}
void leaveWelcome(int) {
}
int keepKeys(bool, uint64_t *) {
    return 0;
}
void keepKnob(bool) {
}
void returnApp(const char *name) {
    snprintf(returned, sizeof(returned), "%s", name);
}
Working::Working() {
}
Working::~Working() {
}
bool Working::stopped() const {
    return false;
}
} // namespace plugin
} // namespace nbt

namespace {

/* Reverse over an application, iDrive back on our empty state before park assist ends. A key
 * just before it, or one iDrive ignores, kept the application away (0.60.3 to 0.60.5). */
void testReturnAfterReverse(uint64_t modeMs, uint64_t maybeMs) {
    plugin::startAppHoldPoll();
    plugin::appReturnCancel();
    returned[0] = 0;
    gui::AppHold hold;
    gui::HmiHold menu;
    bool open = false;
    unsigned releases = 0;
    now = 10000;
    plugin::appReturnLeft("android-auto", gui::ReturnHeld, gui::ReturnForCar, now);
    for (now = 10250; now < 40000 && !returned[0]; now += 250) {
        const bool busy = now < 25000;
        if (now == 20000) {
            menu.focus(gui::HoldBlank, true, now);
            plugin::idriveOnOurs(gui::HoldBlank, true);
        }
        const gui::IdriveScreen screen(!busy, 1, modeMs);
        releases +=
            plugin::pollAppHold(hold, false, now, open, screen) & gui::HoldRelease ? 1u : 0u;
        plugin::pollAppReturn(hold, menu, now, busy, false, now >= modeMs ? modeMs : 0,
                              now >= maybeMs ? maybeMs : 0, &opens);
    }
    CHECK(!strcmp(returned, "android-auto") && now == 25250 && !releases);
}

/* With nobody to come back, the empty state is still left, the car needing the screen or not. */
void testEmptyScreenLeft(bool busy) {
    plugin::startAppHoldPoll();
    plugin::appReturnCancel();
    gui::AppHold hold;
    bool open = false;
    plugin::idriveOnOurs(gui::HoldParent, true);
    unsigned releases = 0;
    for (now = 50000; now <= 51000; now += 250) {
        releases += plugin::pollAppHold(hold, false, now, open, gui::IdriveScreen(!busy, 1, 0)) &
                            gui::HoldRelease
                        ? 1u
                        : 0u;
    }
    CHECK(releases == 1);
    /* onInit again while iDrive was there: what was known of its states is gone with it. */
    plugin::startAppHoldPoll();
    for (; now <= 58000; now += 250) {
        CHECK(!plugin::pollAppHold(hold, false, now, open, gui::IdriveScreen(!busy, 1, 0)));
    }
}

/* iDrive answers the first event late, with the popup asked for already: it goes to our state
 * and shows the popup, which the next event removes. A close then took it off that state. */
void testLateAnswer() {
    const gui::IdriveScreen screen(true, 595, 0, true);
    for (unsigned late = 1010; late < 3000; late += 10) {
        gui::HmiHold menu;
        gui::AppHold hold;
        events[0] = 0;
        plugin::addPopupHandler(app);
        now = 100000;
        CHECK(menu.entry(now, true) & gui::HoldToParent);
        bool raised = false, reached = false;
        for (unsigned ms = 10; ms < 6000; ms += 10) {
            now = 100000 + ms;
            popupQueued = raised && ms < late; // iDrive busy with the first event until then
            if (ms == late) {
                menu.focus(gui::HoldParent, true, now);
                reached = true;
            }
            if (ms == late + 40) {
                popupIs(true);
            }
            if (ms == late + 80) {
                popupIs(false);
                menu.focus(gui::HoldParent, false, now);
                menu.focus(gui::HoldBlank, true, now);
            }
            if (ms % 250 == 0) {
                plugin::pollPopup(app, now, menu, hold, screen);
                if ((menu.poll(now, true) & gui::HoldPopup) && !reached) {
                    plugin::raisePopup(app, now);
                    raised = true;
                }
            }
        }
        CHECK(raised && !strstr(events, "close"));
    }
    popupQueued = false;
}

/* Finalized with the popup on top, then onInit again: no close out of nowhere. */
void testPopupForgotten() {
    const gui::IdriveScreen screen(true, 595, 0, true);
    gui::HmiHold menu;
    gui::AppHold hold;
    plugin::addPopupHandler(app);
    now = 200000;
    plugin::raisePopup(app, now);
    plugin::addPopupHandler(app);
    events[0] = 0;
    now = 300000;
    plugin::pollPopup(app, now, menu, hold, screen);
    CHECK(!events[0]);
}

} // namespace

int main() {
    testReturnAfterReverse(0, 0);
    testReturnAfterReverse(9250, 0);  // a mode key just before reverse
    testReturnAfterReverse(0, 9250);  // a number key
    testReturnAfterReverse(15000, 0); // a mode key during it, which iDrive ignores
    testEmptyScreenLeft(true);
    testEmptyScreenLeft(false);
    testLateAnswer();
    testPopupForgotten();
    puts("plugin hold tests passed");
    return 0;
}
