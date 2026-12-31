// SPDX-License-Identifier: MPL-2.0
#include "hold_popup_poll.hpp"

#include "focus_events.hpp"
#include "framework.hpp"
#include "launcher_spawn.hpp"
#include "nbt/gui/own_popup.hpp"
#include "nbt/log.h"
#include "plugin_life.hpp"
#include "shortcut.hpp"

namespace nbt {
namespace plugin {
namespace {

const unsigned kPopupState = 18; // NbtManager.xml
const unsigned kFocusHandler = 1;
gui::OwnPopup popup; // zero-initialized

void step(bmw::PluginApp *app, gui::OwnPopup::Step what, const char *why) {
    if (what == gui::OwnPopup::Open) {
        focusEvent(app, kOpenEvent);
    } else if (what == gui::OwnPopup::Close) {
        nbt_logf("popup closed: %s", why);
        focusEvent(app, kPopupEvent | kPopupClose);
    }
}

bool onPopupFocus(void *object, const bmw::Parcel &parcel) {
    const Working work;
    if (work.stopped()) {
        return true;
    }
    bool focused = false;
    parcel.readBool(focused);
    nbt_logf("popup focus %d", focused ? 1 : 0);
    step(static_cast<bmw::PluginApp *>(object), popup.focus(focused, nowMs()), "not wanted");
    return true;
}

} // namespace

void addPopupHandler(bmw::PluginApp *app) {
    popup = gui::OwnPopup(); // onInit may come again, after an end that saw no last focus
    addHandler(app, kPopupState, kFocusHandler, &onPopupFocus);
}

void raisePopup(bmw::PluginApp *app, uint64_t now) {
    popup.raised(now);
    focusEvent(app, kPopupEvent);
}

void pollPopup(bmw::PluginApp *app, uint64_t now, gui::HmiHold &hold, const gui::AppHold &appHold,
               const gui::IdriveScreen &screen) {
    hold.mayPopup = screen.popup;
    const bool seeking = hold.seeking() || appHold.seeking();
    const gui::OwnPopup::Need need = hold.blank || hold.parent || appHold.reached()
                                         ? gui::OwnPopup::Reached
                                     : seeking && screen.safe ? gui::OwnPopup::Seeking
                                                              : gui::OwnPopup::Unwanted;
    const bool shown = popup.focused;
    step(app, popup.poll(now, need, focusQueued(kPopupEvent)),
         need == gui::OwnPopup::Unwanted ? "not wanted any more"
         : shown                         ? "iDrive opened nothing from it"
                                         : "iDrive did not show it");
}

} // namespace plugin
} // namespace nbt
