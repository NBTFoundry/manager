// SPDX-License-Identifier: MPL-2.0
#include "focus_loss_poll.hpp"

#include "app_hold_poll.hpp"
#include "nbt/log.h"

namespace nbt {
namespace plugin {
namespace {

gui::FocusLoss tracker; // zero-initialized

} // namespace

void blankFocus(bool focused, uint64_t now, const gui::HmiHold &hold, const gui::AppHold &appHold,
                const PhoneRuntime &phone, MediaFocus &media) {
    nbt_logf("blank state focus %d", focused ? 1 : 0);
    idriveOnOurs(gui::HoldBlank, focused, now);
    const bool manager = hold.blank && hold.shown;
    if (!focused && manager) {
        media.lost(now, phone.contextSafe ? phone.context : -1);
    }
    if (focused) {
        tracker.gained(now);
        return;
    }
    // An application holding iDrive itself, else the manager's window (an
    // application on its panel included: the GUI's "iDrive signal" line names it).
    const char *who = appHold.active()                         ? appHold.app()
                      : manager && hold.phase != gui::HoldIdle ? "manager"
                                                               : NULL;
    if (!who) {
        tracker.forget();
        return;
    }
    const gui::FocusLossCar car = {phone.speedKnown, phone.speed, phone.speedMs};
    tracker.lost(now, who, car);
}

void parentFocus(bool focused, uint64_t now) {
    nbt_logf("parent state focus %d", focused ? 1 : 0);
    idriveOnOurs(gui::HoldParent, focused, now);
    if (focused) {
        tracker.parent(now);
    }
}

void focusActionsSent(unsigned actions, uint64_t now) {
    if (actions & (gui::HoldRelease | gui::HoldReopen)) {
        tracker.released(now);
    }
}

void pollFocusLoss(uint64_t now, const PhoneRuntime &phone, const CaptureDiagLogState &capture) {
    tracker.observe(phone.context, capture.live, capture.keyMs, capture.mediaMs);
    char line[256];
    if (tracker.poll(now, phone.screenNeed(), phone.screen, line, sizeof(line))) {
        nbt_logf("%s", line);
    }
}

} // namespace plugin
} // namespace nbt
