// SPDX-License-Identifier: MPL-2.0
#include "app_return_poll.hpp"

#include "nbt/gui/shortcut_record.hpp"
#include "nbt/log.h"
#include "phone_runtime.hpp"

#include <string.h>

namespace nbt {
namespace plugin {
namespace {

gui::AppReturn tracker;
uint64_t asideMs = 0; // the manager sent aside, the GUI's note awaited; 0 none

const char *causeText(gui::ReturnCause cause, bool blank) {
    return blank                            ? "iDrive came back to the manager's screen"
           : cause == gui::ReturnForManager ? "the manager closed"
                                            : "the car no longer needs the screen";
}

} // namespace

void appReturnAside(uint64_t now) {
    asideMs = now ? now : 1;
}

void appReturnLeft(const char *app, gui::ReturnKind kind, gui::ReturnCause cause, uint64_t now) {
    tracker.left(app, kind, cause, now);
    nbt_logf("%s left the screen (%s): it comes back after", app,
             cause == gui::ReturnForManager ? "the manager opened over it" : "iDrive took it");
}

void appReturnCancel() {
    asideMs = 0; // discard an outstanding GUI note when another entry wins
    if (tracker.pending()) {
        nbt_logf("%s stays aside: the driver chose another screen", tracker.app());
    }
    tracker.cancel();
}

void appReturnResumed() {
    if (tracker.pending()) {
        nbt_logf("%s resumed: iDrive gave the screen back", tracker.app());
    }
    tracker.cancel();
    asideMs = 0;
}

void pollAppReturn(gui::AppHold &appHold, const gui::HmiHold &hold, uint64_t now, bool busy,
                   bool manager, uint64_t choiceMs, uint64_t maybeMs, bool (*open)()) {
    if (asideMs) {
        gui::ShortcutRecord note;
        if (gui::shortcutRecordRead(gui::kAppReturnPath, note) && note.word == gui::ShortcutStart &&
            note.ms + 1000 >= asideMs) {
            appReturnLeft(note.app, gui::ReturnShown, gui::ReturnForCar, note.ms);
            note.word = gui::ShortcutTaken;
            (void)gui::shortcutRecordWrite(gui::kAppReturnPath, note);
            asideMs = 0;
        } else if (gui::returnNoteWaitOver(asideMs, now)) {
            asideMs = 0; // nothing of ours was on the panel
        }
    }
    if (appHold.active()) {
        appReturnCancel(); // an application holds iDrive (maybe this one, back by itself)
    }
    const bool ours = manager || hold.phase != gui::HoldIdle;
    const bool blank = hold.blank && hold.phase == gui::HoldIdle;
    const uint64_t parentMs = hold.parent ? hold.parentMs : 0;
    const gui::ReturnCause cause = tracker.cause();
    const gui::ReturnKind kind = tracker.poll(now, busy, ours, blank, choiceMs, parentMs, maybeMs);
    if (kind == gui::ReturnNone) {
        return;
    }
    gui::ShortcutRecord start; // as an App shortcut starts it (shortcut_record.hpp)
    memset(&start, 0, sizeof(start));
    start.ms = now;
    start.word = gui::ShortcutStart;
    memcpy(start.app, tracker.app(), sizeof(start.app));
    nbt_logf("%s comes back: %s", start.app, causeText(cause, blank || parentMs != 0));
    if (kind == gui::ReturnHeld) {
        appHold.readmit(start.app);
        returnApp(start.app);
    } else if (!gui::shortcutRecordWrite(gui::kShortcutRecordPath, start) || !open()) {
        nbt_logf("%s could not come back", start.app);
    }
}

} // namespace plugin
} // namespace nbt
