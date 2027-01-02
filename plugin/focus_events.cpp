// SPDX-License-Identifier: MPL-2.0
// Focus events from the plugin's sender thread (focus_events.hpp).
#include "focus_events.hpp"

#include "framework.hpp"
#include "hmi_threads.hpp"
#include "hold_popup_poll.hpp"
#include "nbt/gui/focus_sender.hpp"
#include "nbt/gui/hmi_hold.hpp"
#include "nbt/log.h"
#include "nbt/platform/unit.hpp"

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

namespace nbt {
namespace plugin {

namespace {
nbt::gui::FocusSender sender;
bool threaded = false;

uint64_t clockMs() {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts)) {
        return 0;
    }
    return static_cast<uint64_t>(ts.tv_sec) * 1000u + static_cast<uint64_t>(ts.tv_nsec) / 1000000u;
}

// The id to ask iDrive for: on the NBT, each use of 50, 51 or 52 takes the next of its turns.
unsigned turnOf(unsigned event) {
    static unsigned uses[3] = {0, 0, 0};
    if (platform::unit().focusWearsOut && event >= kHoldEvent && event <= kOpenEvent) {
        return event + uses[event - kHoldEvent]++ % kFocusTurns * kFocusTurnStep;
    }
    return event;
}

void fire(bmw::PluginApp *app, unsigned event) {
    const uint64_t start = clockMs();
    const unsigned id = event & ~kPopupClose;
    const char *what = event == kPopupEvent  ? " (popup)"
                       : event & kPopupClose ? " (popup close)"
                                             : "";
    nbt_logf("focus event %u%s begin", id, what);
    if (event & kPopupClose) {
        const bmw::Parcel closed(false);
        app->triggerEvent(id, closed);
    } else {
        app->triggerEvent(turnOf(event));
    }
    nbt_logf("focus event %u%s returned after %u ms", id, what,
             static_cast<unsigned>(clockMs() - start));
}

void fireOnSender(void *app, unsigned event) {
    static bool named = false;
    if (!named) {
        named = true;
        nameThread("nbt focus");
    }
    fire(static_cast<bmw::PluginApp *>(app), event);
}

void onStuck(void *, unsigned event, unsigned elapsedMs) {
    static bool named = false;
    if (!named) {
        named = true;
        nameThread("nbt focus watch");
    }
    nbt_logf("focus event %u has not returned after %u ms", event, elapsedMs);
    char why[48];
    snprintf(why, sizeof(why), "focus event %u, %u ms", event, elapsedMs);
    logHmiThreads(why);
}
} // namespace

void startFocusEvents(bmw::PluginApp *app) {
    threaded = sender.start(&fireOnSender, &onStuck, &clockMs, app);
    if (!threaded) {
        nbt_logf("focus sender not started; focus events from the plugin thread");
    }
}

void stopFocusEvents() {
    if (threaded) {
        sender.stop();
        threaded = false;
    }
}

void focusEvent(bmw::PluginApp *app, unsigned event) {
    if (!threaded) {
        fire(app, event);
        return;
    }
    if (!sender.send(event)) {
        uint64_t since = 0;
        const unsigned current = sender.current(since);
        nbt_logf("focus event %u dropped: event %u in iDrive for %u ms", event, current,
                 current ? static_cast<unsigned>(clockMs() - since) : 0u);
    }
}

bool focusQueued(unsigned event) {
    return threaded && sender.queued(event);
}

bool focusStuck() {
    return threaded && sender.stuck();
}

void holdFocusEvents(bmw::PluginApp *app, unsigned actions) {
    if (actions & nbt::gui::HoldReopen) {
        focusEvent(app, kReleaseEvent);
        focusEvent(app, kOpenEvent);
    }
    if (actions & nbt::gui::HoldPopup) {
        raisePopup(app, clockMs());
    }
    if (actions & nbt::gui::HoldToParent) {
        focusEvent(app, kOpenEvent);
    }
    if (actions & nbt::gui::HoldFocus) {
        focusEvent(app, kHoldEvent);
    }
    if (actions & nbt::gui::HoldRelease) {
        focusEvent(app, kReleaseEvent);
    }
}

HoldActionsText::HoldActionsText(unsigned actions) {
    static const struct {
        unsigned bit;
        const char *text;
    } kNames[] = {{nbt::gui::HoldSpawn, " spawn"},
                  {nbt::gui::HoldReopen, " reopen (list, then open)"},
                  {nbt::gui::HoldToParent, " open"},
                  {nbt::gui::HoldFocus, " hold"},
                  {nbt::gui::HoldRelease, " release"},
                  {nbt::gui::HoldAside, " aside"},
                  {nbt::gui::HoldPause, " pause"},
                  {nbt::gui::HoldShow, " show"},
                  {nbt::gui::HoldPopup, " popup (then open)"}};
    text[0] = 0;
    for (size_t i = 0; i < sizeof(kNames) / sizeof(kNames[0]); ++i) {
        if ((actions & kNames[i].bit) && strlen(text) + strlen(kNames[i].text) < sizeof(text)) {
            strcat(text, kNames[i].text);
        }
    }
}

} // namespace plugin
} // namespace nbt
