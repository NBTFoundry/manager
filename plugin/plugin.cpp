// SPDX-License-Identifier: MPL-2.0
// PluginApp ABI bridge (reconstructed from the target libraries). The entry starts the launcher
// and holds iDrive on an inert state while the manager is shown (nbt/gui/hmi_hold.hpp). Callbacks
// and runnables run on the app's thread; focus events on the sender thread (focus_events.hpp).
#include "nbt/gui/hmi_hold.hpp"
#include "nbt/log.h"

#include <dlfcn.h>
#include <errno.h>
#include <new>
#include <stdint.h>
#include <string.h>

#include "app_hold_poll.hpp"
#include "app_return_poll.hpp"
#include "capture_diag.hpp"
#include "car_data.hpp"
#include "car_language.hpp"
#include "focus_events.hpp"
#include "focus_loss_poll.hpp"
#include "framework.hpp"
#include "hold_signal.hpp"
#include "launcher_spawn.hpp"
#include "media_focus.hpp"
#include "phone_runtime.hpp"
#include "plugin_life.hpp"
#include "shortcut.hpp"

using nbt::plugin::guiRunning;
using nbt::plugin::logError;
using nbt::plugin::nowMs;
using nbt::plugin::signalGui;
using nbt::plugin::spawnLauncher;

namespace {
const unsigned kOpenAction = 2;
const unsigned kBlankState = 14;
const unsigned kParentState = 15;
const unsigned kFocusHandler = 1;
const size_t kObjectBytes = 0x200; // used: 0x178 on EntryNav2, 0x15C on EVO, 0x130 on NBT
uint64_t objectStorage[kObjectBytes / sizeof(uint64_t)];
void *vtable[bmw::kPluginAppEntries + 2];
bmw::PluginApp *instance = NULL;
uint64_t holdStorage[(sizeof(nbt::gui::HmiHold) + sizeof(uint64_t) - 1) / sizeof(uint64_t)];
nbt::gui::HmiHold *hold = NULL;
uint64_t appHoldStorage[(sizeof(nbt::gui::AppHold) + sizeof(uint64_t) - 1) / sizeof(uint64_t)];
nbt::gui::AppHold *appHold = NULL; // an application's (capability `hold`)

struct PollRunnable {
    void **vptr;
} pollRunnable;
void *pollVtable[5];
bool polling = false;
nbt::plugin::PhoneRuntime phoneRuntime;
nbt::plugin::CarLanguage carLanguage;
nbt::plugin::CarData carData;
nbt::plugin::CaptureDiagLogState captureDiagState;
nbt::plugin::MediaFocus mediaFocus;
bool requestOpen(bmw::PluginApp *app, bool phone = false);
bool openToReturn() { // an application the manager shows comes back (app_return_poll.hpp)
    return requestOpen(instance, false);
}

// The focus events and the next poll, for the manager's hold and an application's.
void sendFocus(bmw::PluginApp *app, unsigned actions) {
    nbt::plugin::focusActionsSent(actions, nowMs());
    nbt::plugin::holdFocusEvents(app, actions);
    if ((actions & nbt::gui::HoldPoll) && !polling) {
        polling = true;
        app->post(reinterpret_cast<bmw::Runnable *>(&pollRunnable), nbt::gui::kHoldPollMs);
    }
}

void apply(bmw::PluginApp *app, unsigned actions) {
    if (actions & ~static_cast<unsigned>(nbt::gui::HoldPoll)) {
        char text[96];
        nbt::plugin::holdActionsText(actions, text, sizeof(text));
        nbt_logf("hold phase %d:%s", static_cast<int>(hold->phase), text);
    }
    nbt::plugin::signalHoldActions(actions);
    sendFocus(app, actions);
}

// Focus events for an application's hold; its answers are written by pollAppHold.
void applyApp(bmw::PluginApp *app, unsigned actions) {
    const unsigned told = actions & (nbt::gui::HoldReopen | nbt::gui::HoldToParent |
                                     nbt::gui::HoldFocus | nbt::gui::HoldRelease);
    if (told) {
        char text[96];
        nbt::plugin::holdActionsText(told, text, sizeof(text));
        nbt_logf("application hold %s:%s", appHold->app(), text);
    }
    sendFocus(app, actions);
}

void pollAppHold(bmw::PluginApp *app) {
    bool open = false;
    const uint64_t now = nowMs();
    applyApp(app, nbt::plugin::pollAppHold(*appHold, hold->phase != nbt::gui::HoldIdle, now, open));
    if (appHold->idriveTook()) {
        nbt::plugin::appReturnLeft(appHold->app(), nbt::gui::ReturnHeld, nbt::gui::ReturnForCar,
                                   now);
    }
    if (open && !requestOpen(app, false)) {
        sendFocus(app, nbt::gui::HoldRelease); // iDrive back to a screen of its own
    }
}

void runnableNoop(void *) {
}
nbt::gui::BriefHint brief() { // what iDrive shows while kept, the car first (brief_aside.hpp)
    return mediaFocus.brief(phoneRuntime.context, phoneRuntime.contextSafe,
                            phoneRuntime.carNeedsScreen(), captureDiagState.keyMs);
}

void runnablePoll(void *) {
    const nbt::plugin::Working work;
    polling = false;
    if (!work.stopped() && instance && hold) {
        if (nbt::plugin::holdsStuck(*hold, *appHold)) {
            signalGui(nbt::gui::SignalAside);
        }
        const uint64_t now = nowMs();
        const bool running = guiRunning();
        nbt::plugin::lifePoll(now);
        if (phoneRuntime.doorDue(now, running)) {
            (void)spawnLauncher("--door", false);
        }
        if (phoneRuntime.shimCheckDue(now)) {
            (void)spawnLauncher("--shim-check", false);
        }
        if (phoneRuntime.autostartDue(now)) { // with iDrive's preloads: applications draw
            (void)spawnLauncher("--autostart");
        }
        const char *held = appHold->active() ? appHold->app() : NULL;
        const nbt::plugin::PhoneStep step =
            phoneRuntime.poll(now, *hold, running, held, captureDiagState.pressMs);
        if (step == nbt::plugin::PhoneOpen && !requestOpen(instance, true)) {
            phoneRuntime.openFailed();
        } else if (step == nbt::plugin::PhoneOpen && held) {
            nbt::plugin::appReturnLeft(held, nbt::gui::ReturnHeld, nbt::gui::ReturnForManager, now);
        } else if (step == nbt::plugin::PhoneShowBare || step == nbt::plugin::PhoneFront) {
            hold->shown = true; // nbt/gui/phone_show.hpp
            signalGui(step == nbt::plugin::PhoneFront ? nbt::gui::SignalFront
                                                      : nbt::gui::SignalShow);
        } else if (step == nbt::plugin::PhoneAside ||
                   (step == nbt::plugin::PhoneGiveUp && !hold->shown)) {
            const bool ours = hold->blank || hold->parent;
            hold->reset();
            signalGui(nbt::gui::SignalAside);
            apply(instance, ours ? static_cast<unsigned>(nbt::gui::HoldRelease) : 0u);
        }
        nbt::plugin::pollCaptureDiag(captureDiagState);
        nbt::plugin::pollFocusLoss(now, phoneRuntime, captureDiagState);
        const bool safe = phoneRuntime.contextSafe &&
                          !nbt::gui::phoneParking(phoneRuntime.gear, phoneRuntime.pdc);
        apply(instance, mediaFocus.holdActions(*hold, now, running, captureDiagState.mediaMs,
                                               captureDiagState.keyMs, phoneRuntime.context,
                                               phoneRuntime.contextMs, safe, brief()));
        if (nbt::plugin::shortcutOpenDue(now)) {
            (void)requestOpen(instance, false);
        }
        pollAppHold(instance);
        nbt::plugin::pollAppReturn(*appHold, *hold, now, phoneRuntime.carNeedsScreen(),
                                   running || phoneRuntime.opening, captureDiagState.modeMs,
                                   captureDiagState.maybeMs, &openToReturn);
        nbt::plugin::pollShortcutEntries(instance, now);
        carLanguage.poll(now);
        carData.poll(now);
        if (!polling) {
            polling = true;
            instance->post(reinterpret_cast<bmw::Runnable *>(&pollRunnable),
                           phoneRuntime.probing()           ? 100
                           : nbt::plugin::shortcutPending() ? 250
                                                            : 1000);
        }
    }
}

bool requestOpen(bmw::PluginApp *app, bool phone) {
    (void)nbt_log_open_path(NBT_LOG_PATH, "plugin");
    nbt::plugin::appReturnCancel(); // the phone's open names what it opens over after
    const bool running = guiRunning();
    nbt_logf("%s; manager %s", phone ? "opening for the phone" : "entry selected",
             running ? "running" : "not running");
    unsigned actions = hold->entry(nowMs(), running, phone && !nbt::plugin::kKeysReachIdrive);
    if ((actions & nbt::gui::HoldSpawn) && !spawnLauncher()) {
        hold->reset();
        return false;
    }
    apply(app, actions);
    return true;
}

bool openManager(void *object, const bmw::Parcel &) {
    const nbt::plugin::Working work;
    return !work.stopped() && requestOpen(static_cast<bmw::PluginApp *>(object), false);
}

bool onBlankFocus(void *object, const bmw::Parcel &parcel) {
    const nbt::plugin::Working work;
    if (work.stopped()) {
        return true;
    }
    bool focused = false;
    parcel.readBool(focused);
    const uint64_t now = nowMs();
    nbt::plugin::blankFocus(focused, now, *hold, *appHold, phoneRuntime, mediaFocus);
    hold->focus(nbt::gui::HoldBlank, focused, now);
    appHold->focus(nbt::gui::HoldBlank, focused, now);
    if (focused && hold->kept) { // a kept application resumes now, not at the next poll
        apply(static_cast<bmw::PluginApp *>(object), hold->poll(now, guiRunning(), brief()));
    }
    return true;
}

bool onParentFocus(void *object, const bmw::Parcel &parcel) {
    const nbt::plugin::Working work;
    if (work.stopped()) {
        return true;
    }
    bool focused = false;
    parcel.readBool(focused);
    nbt::plugin::parentFocus(focused, nowMs());
    hold->focus(nbt::gui::HoldParent, focused, nowMs());
    appHold->focus(nbt::gui::HoldParent, focused, nowMs());
    if (focused) {
        // Hold again now, not at the next poll (up to 250 ms): a second BACK or
        // a knob turn in that window took iDrive out of the manager (dev88).
        apply(static_cast<bmw::PluginApp *>(object), hold->poll(nowMs(), guiRunning(), brief()));
        pollAppHold(static_cast<bmw::PluginApp *>(object));
    }
    return true;
}

bool onInit(bmw::PluginApp *app) {
    if (!nbt::plugin::lifeOpen(nowMs())) {
        return app->onInit();
    }
    bmw::ActionDelegate action = {app, &openManager};
    void **base = reinterpret_cast<void **>(dlsym(RTLD_DEFAULT, "_ZTVN3bmw8RunnableE"));
    if (base) {
        memcpy(pollVtable, base, 2 * sizeof(void *));
    }
    pollVtable[2] = reinterpret_cast<void *>(&runnableNoop);
    pollVtable[3] = reinterpret_cast<void *>(&runnableNoop);
    pollVtable[4] = reinterpret_cast<void *>(&runnablePoll);
    pollRunnable.vptr = pollVtable + 2;
    hold = new (holdStorage) nbt::gui::HmiHold();
    appHold = new (appHoldStorage) nbt::gui::AppHold();
    app->addHandler(kOpenAction, action);
    nbt::plugin::addHandler(app, kBlankState, kFocusHandler, &onBlankFocus);
    nbt::plugin::addHandler(app, kParentState, kFocusHandler, &onParentFocus);
    nbt::plugin::addShortcutHandlers(app);
    const bool initialized = app->onInit();
    if (initialized) {
        nbt::plugin::startFocusEvents(app);
        nbt::plugin::pollShortcutEntries(app, nowMs());
        phoneRuntime.start(app, nowMs());
        carLanguage.start(app, nowMs());
        carData.start(app);
        polling = true;
        app->post(reinterpret_cast<bmw::Runnable *>(&pollRunnable), 1000);
    }
    return initialized;
}

void onFinalize(bmw::PluginApp *app) {
    nbt::plugin::lifeFinish();
    carData.stop();
    carLanguage.stop();
    phoneRuntime.stop();
    nbt::plugin::stopFocusEvents();
    if (hold) {
        hold->~HmiHold();
        hold = NULL;
    }
    if (appHold) {
        appHold->~AppHold();
        appHold = NULL;
    }
    nbt_log_close();
    app->onFinalize();
}

bmw::PluginApp *create(bmw::IDispatcher &dispatcher, const char *name, const bmw::Bundle &params,
                       const bmw::Bundle &config) {
    if (instance) {
        return NULL;
    }
    nbt::plugin::watchStart(nbt::plugin::lifeBegin());
    memset(objectStorage, 0, sizeof(objectStorage));
    bmw::PluginApp *app = new (objectStorage)
        bmw::PluginApp(dispatcher, bmw::BasicString<char>(name ? name : "NbtManager"),
#if !defined(NBT_PLUGIN_ORIGINAL_NBT)
                       1, 0, bmw::RHMI_INTERFACE_VERSION_1,
#endif
                       params, config);
    void **base = *reinterpret_cast<void ***>(app);
    memcpy(vtable, base - 2, sizeof(vtable));
    vtable[2 + bmw::kOnInitSlot] = reinterpret_cast<void *>(&onInit);
    vtable[2 + bmw::kOnFinalizeSlot] = reinterpret_cast<void *>(&onFinalize);
    *reinterpret_cast<void ***>(app) = vtable + 2;
    instance = app;
    return app;
}

void destroy(void *app) {
    if (!app || app != instance) {
        return;
    }
    instance = NULL;
    void **table = *reinterpret_cast<void ***>(app);
    reinterpret_cast<void (*)(void *)>(table[0])(app);
}
} // namespace

extern "C" {
__attribute__((visibility("default"))) bmw::PluginAppInfo pluginAppInfo = {
    1, // major
    0, // minor
    "App Manager",
    "NBT Manager",
#if !defined(NBT_PLUGIN_ORIGINAL_NBT)
    1, // interfaceVersion
#endif
    &create,
    &destroy,
};
}
