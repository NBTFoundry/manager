// SPDX-License-Identifier: MPL-2.0
#include "app_hold_poll.hpp"

#include "app_return_poll.hpp"
#include "focus_events.hpp"
#include "hmi_key.hpp"
#include "launcher_spawn.hpp"
#include "nbt/gui/left_over.hpp"
#include "nbt/log.h"

#include <errno.h>

namespace nbt {
namespace plugin {
namespace {

uint64_t answerSequence = 0;
gui::HeldBack heldBack; // zero-initialized, no constructor
gui::LeftOver leftOver; // the same
bool stuckHandled = false;

} // namespace

void answerApp(const char *name, gui::AppAnswer answer) {
    const uint64_t now = nowMs();
    answerSequence = now > answerSequence ? now : answerSequence + 1;
    if (gui::appHoldAnswerWrite(gui::kAppHoldAnswerDir, name, answerSequence, answer)) {
        logError("cannot answer the application's hold", errno);
    }
    nbt_logf("application hold %s: %s", name, answer == gui::AnswerHeld ? "held" : "aside");
}

unsigned pollAppHold(gui::AppHold &hold, bool manager, uint64_t now, bool &open,
                     const gui::IdriveScreen &screen) {
    gui::AppRequest request;
    const bool fresh = gui::appHoldRelayRead(gui::kAppHoldRelayPath, now, request);
    char name[NBT_HOLD_APP_MAX + 1];
    gui::AppAnswer answer = gui::AnswerNone;
    const bool was = hold.active(), wasOver = hold.overIdrive(), wasRefused = hold.refused();
    const unsigned actions =
        hold.poll(now, fresh ? &request : NULL, manager, name, answer, &screen);
    const bool over = hold.overIdrive();
    if (over && !wasOver) {
        nbt_logf("application hold %s: no answer from iDrive yet; shown over its screen %d, with "
                 "touch and controller",
                 hold.app(), screen.context);
    } else if (wasOver && !over) {
        nbt_logf("application hold %s: no longer over iDrive's screen (screen %d%s)", hold.app(),
                 screen.context, screen.safe ? "" : ", the car needs it");
    }
    if (hold.refused() && !wasRefused) {
        nbt_logf("application hold %s: iDrive answered none of its focus events", hold.app());
        leaveWelcome(screen.context);
    }
    keepKnob(over);
    if (answer != gui::AnswerNone) {
        answerApp(name, answer);
    }
    if (hold.idriveTook()) {
        appReturnLeft(hold.app(), gui::ReturnHeld, gui::ReturnForCar, now);
    }
    uint64_t upMs = 0;
    const int back = keepKeys(hold.active(), &upMs);
    const bool released = was && !hold.active() && answer == gui::AnswerNone;
    const gui::HeldBack::Step step = heldBack.poll(now, released, back, upMs);
    open = step == gui::HeldBack::Open;
    // Under a camera or a call, iDrive on our state is what brings the application back at once
    // after it (app_return.hpp): left there.
    const bool returns = !screen.safe && appReturnPending();
    if (leftOver.poll(now, manager || hold.active() || step != gui::HeldBack::Nothing || returns)) {
        nbt_logf("iDrive is on the manager's empty screen, and nothing holds it: sent back");
        return actions | gui::HoldRelease | gui::HoldPoll;
    }
    if (step == gui::HeldBack::Nothing) {
        return actions | (leftOver.here() ? static_cast<unsigned>(gui::HoldPoll) : 0u);
    }
    if (released) {
        nbt_logf("application hold %s: let go with BACK down; the manager opens in its place%s",
                 hold.app(), step == gui::HeldBack::Wait ? " once BACK is up" : "");
    }
    // iDrive stays on the blank state for the manager: no release.
    return (actions & ~static_cast<unsigned>(gui::HoldRelease)) |
           (step == gui::HeldBack::Wait ? static_cast<unsigned>(gui::HoldPoll) : 0u);
}

void idriveOnOurs(gui::HoldState state, bool focused) {
    leftOver.focus(state, focused);
}

void startAppHoldPoll() {
    heldBack = gui::HeldBack();
    leftOver = gui::LeftOver();
    stuckHandled = false;
}

void resetAppHoldPoll() {
    heldBack.leaveMs = 0;
}

bool holdsStuck(gui::HmiHold &hold, gui::AppHold &appHold) {
    if (!focusStuck()) {
        stuckHandled = false;
        return false;
    }
    if (stuckHandled) {
        return false;
    }
    stuckHandled = true;
    nbt_logf("iDrive does not answer; hold dropped, manager aside");
    hold.reset();
    if (appHold.stalled(nowMs())) {
        nbt_logf("application hold %s: stays over iDrive's screen", appHold.app());
        return true;
    }
    if (appHold.active()) {
        answerApp(appHold.app(), gui::AnswerAside);
    }
    appHold.reset();
    resetAppHoldPoll();
    return true;
}

} // namespace plugin
} // namespace nbt
