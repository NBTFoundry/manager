// SPDX-License-Identifier: MPL-2.0
// An application's hold (bridge 1.6, capability `hold`): include/nbt/gui/hmi_hold.hpp.
#include "nbt/gui/hmi_hold.hpp"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace nbt {
namespace gui {

AppHold::AppHold()
    : hold_(), over_(), app_(), sequence_(0), askedMs_(0), active_(false), idriveTook_(false),
      asideKnown_(false), asideSequence_(0), asideApp_() {
    over_.reset();
}

void AppHold::readmit(const char *app) {
    if (asideKnown_ && app && !strcmp(asideApp_, app)) {
        asideKnown_ = false;
    }
}

void AppHold::reset() {
    *this = AppHold();
}

void AppHold::focus(HoldState state, bool focused, uint64_t now) {
    hold_.focus(state, focused, now);
}

bool AppHold::stalled(uint64_t now) {
    if (!overIdrive()) {
        return false;
    }
    hold_.reset();
    (void)hold_.entry(now, true); // its next try is the first iDrive gets
    return true;
}

unsigned AppHold::stepAside(char answerApp[NBT_HOLD_APP_MAX + 1], AppAnswer &answer) {
    memcpy(answerApp, app_, sizeof(app_));
    answer = AnswerAside;
    asideKnown_ = true;
    asideSequence_ = sequence_;
    memcpy(asideApp_, app_, sizeof(app_));
    active_ = false;
    over_.reset();
    hold_.reset();
    return 0;
}

unsigned AppHold::poll(uint64_t now, const AppRequest *request, bool manager,
                       char answerApp[NBT_HOLD_APP_MAX + 1], AppAnswer &answer,
                       const IdriveScreen *screen) {
    answer = AnswerNone;
    answerApp[0] = 0;
    idriveTook_ = false;
    const bool wants =
        request && (request->word == NBT_HOLD_HOLD || request->word == NBT_HOLD_PEEK);
    if (active_) {
        const bool same = request && !strcmp(request->app, app_);
        if (manager || (wants && !same)) {
            // The manager's window or another application takes iDrive: no
            // release event, the hold goes on for them.
            stepAside(answerApp, answer);
            if (manager) {
                return 0;
            }
        } else if (!wants) {
            // Released, or its host stopped refreshing the request (it ended).
            const unsigned actions = hold_.blank || hold_.parent ? HoldRelease : 0;
            active_ = false;
            over_.reset();
            hold_.reset();
            return actions;
        } else {
            sequence_ = request->sequence;
            if (request->word == NBT_HOLD_PEEK) {
                return HoldPoll; // iDrive's own bar is up: keep the state, enforce nothing
            }
            hold_.mayPopup = screen && screen->popup;
            unsigned actions = hold_.poll(now, true);
            if (actions & HoldShow) {
                memcpy(answerApp, app_, sizeof(app_));
                answer = AnswerHeld;
            }
            if (actions & HoldAside) {
                stepAside(answerApp, answer);
                idriveTook_ = true;
                return HoldPoll;
            }
            if (screen) {
                // Never held, and no answer in time: its input follows its picture.
                const bool due = hold_.unanswered ||
                                 (!hold_.seen && now >= askedMs_ && now - askedMs_ >= kAppInputMs);
                if (screen->view && due && !hold_.parent && !over_.on) {
                    stepAside(answerApp, answer); // its picture is over the camera
                    idriveTook_ = true;
                    return HoldPoll;
                }
                if (over_.on && !hold_.unanswered && screen->context >= 0) {
                    over_.screen = screen->context; // the hold's own events move iDrive
                }
                const PhoneShow::Action over =
                    over_.poll(now, due, true, hold_.blank || hold_.parent, screen->safe,
                               screen->context, screen->keyMs);
                if (over == PhoneShow::Show) {
                    memcpy(answerApp, app_, sizeof(app_));
                    answer = AnswerHeld;
                } else if (over == PhoneShow::Aside) {
                    stepAside(answerApp, answer);
                    idriveTook_ = true;
                    return HoldPoll;
                }
            }
            return actions & ~static_cast<unsigned>(HoldShow);
        }
    }
    if (!wants || request->word != NBT_HOLD_HOLD) {
        return 0;
    }
    if (asideKnown_ && asideSequence_ == request->sequence && !strcmp(asideApp_, request->app)) {
        return 0; // told aside: a new request holds again
    }
    if (manager) { // it waits for the manager to close, but not over the view behind the car
        if (screen && screen->view) {
            memcpy(app_, request->app, sizeof(app_));
            sequence_ = request->sequence;
            stepAside(answerApp, answer);
            idriveTook_ = true;
        }
        return 0;
    }
    active_ = true;
    asideKnown_ = false;
    memcpy(app_, request->app, sizeof(app_));
    sequence_ = request->sequence;
    askedMs_ = now;
    over_.reset();
    hold_.reset();
    return hold_.entry(now, true) & ~static_cast<unsigned>(HoldSpawn);
}

HeldBack::Step HeldBack::poll(uint64_t now, bool released, int back, uint64_t upMs) {
    if (released && !leaveMs &&
        (back == 1 || (back == 0 && upMs && now >= upMs && now - upMs <= kBackLeaveMs))) {
        leaveMs = now ? now : 1;
    }
    if (!leaveMs) {
        return Nothing;
    }
    if (back == 1 && now >= leaveMs && now - leaveMs < kBackWaitMs) {
        return Wait;
    }
    leaveMs = 0;
    return Open;
}

const char *appHoldRelayPath() {
#ifdef NBT_TESTING
    if (getenv("NBT_TEST_HOLD_RELAY")) {
        return getenv("NBT_TEST_HOLD_RELAY");
    }
#endif
    return kAppHoldRelayPath;
}

bool appHoldRelayRead(const char *path, uint64_t now, AppRequest &out) {
    char text[NBT_HOLD_LINE_MAX + 1];
    const int count = shmemReadLine(path, text, sizeof(text));
    uint64_t ms = 0;
    return count > 0 &&
           !nbt_hold_relay_parse(text, static_cast<size_t>(count), &ms, &out.sequence, out.app,
                                 &out.word) &&
           now >= ms && now - ms <= NBT_HOLD_FRESH_MS;
}

int appHoldRelayWrite(const char *path, uint64_t now, uint64_t sequence, const char *app,
                      nbt_hold_word word) {
    char text[NBT_HOLD_LINE_MAX + 1];
    const int length = nbt_hold_relay_format(now, sequence, app, word, text, sizeof(text));
    return length < 0 || !path ? -1 : shmemWriteLine(path, text, static_cast<size_t>(length));
}

int appHoldAnswerPath(const char *dir, const char *app, char *out, size_t size) {
    char probe[NBT_HOLD_LINE_MAX + 1];
    // The name is checked as the relay checks it.
    if (!dir || !app || nbt_hold_relay_format(0, 0, app, NBT_HOLD_HOLD, probe, sizeof(probe)) < 0) {
        return -1;
    }
    const int n = snprintf(out, size, "%s/nbt-bridge1-%s.hmi", dir, app);
    return n < 0 || static_cast<size_t>(n) >= size ? -1 : 0;
}

int appHoldAnswerWrite(const char *dir, const char *app, uint64_t sequence, AppAnswer answer) {
    char path[160], text[NBT_HOLD_LINE_MAX + 1];
    if (answer == AnswerNone || appHoldAnswerPath(dir, app, path, sizeof(path))) {
        return -1;
    }
    const int length = nbt_hold_state_format(
        sequence, answer == AnswerHeld ? NBT_HOLD_HELD : NBT_HOLD_ASIDE, text, sizeof(text));
    return length < 0 ? -1 : shmemWriteLine(path, text, static_cast<size_t>(length));
}

} // namespace gui
} // namespace nbt
