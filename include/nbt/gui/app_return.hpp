// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_GUI_APP_RETURN_HPP
#define NBT_GUI_APP_RETURN_HPP
#include "nbt/bridge_hold.h"
#include <stdint.h>
/* An application of ours that left the screen for something that passes comes
 * back once it has passed, whatever the application (the plugin's polls):
 *  - iDrive took the screen for the car: reverse gear, park assist, a camera
 *    view, a call. The application returns when the car no longer needs the
 *    screen or iDrive restores our blank or parent state. A native key
 *    suppresses an inferred return. The blank state remains explicit.
 *  - the phone opened the manager over it: it returns once the manager closed.
 * How it returns depends on how it was shown: on the manager's panel (`show`),
 * the manager opens and starts it again, which continues it; holding iDrive
 * itself (`hold`), it is held again and its host asked to show it. Plugin-safe:
 * no heap, no STL. */
namespace nbt {
namespace gui {
enum ReturnKind { ReturnNone, ReturnShown, ReturnHeld };
enum ReturnCause { ReturnForCar, ReturnForManager };
/* A paused application is stopped after 2 minutes (nbt/process/app_pause.hpp):
 * one shown by the manager returns before that or not at all. */
const uint64_t kReturnShownMs = 110000;
const uint64_t kReturnHeldMs = 30u * 60u * 1000u;
/* Keep the lookback short. After loss, allow delayed gear and camera polls. */
const uint64_t kReturnSettleMs = 2500;
const uint64_t kReturnLateMs = 5000;
/* The car no longer needs the screen this long before the application returns. */
const uint64_t kReturnCalmMs = 1000;
/* After the manager is sent aside, the plugin waits this long for the GUI's
 * note naming what it paused (kAppReturnPath). */
const uint64_t kReturnNoteMs = 3000;
/* True once that wait is over. The aside is stamped within a plugin poll,
 * after the poll read its clock: a `nowMs` before `asideMs` is still in it. */
bool returnNoteWaitOver(uint64_t asideMs, uint64_t nowMs);
/* What the GUI paused when iDrive took the screen: "<ms> start <app>" (the
 * shortcut record's format, nbt/gui/shortcut_record.hpp). */
static const char kAppReturnPath[] = "/dev/shmem/nbt-manager.app-return";
/* kAppReturnPath (tests: NBT_TEST_APP_RETURN). */
const char *appReturnPath();
/* iDrive's communication.callStatus0/1, `{"callStatus":{"id":0,"state":1}}`:
 * a call while "state" is not 0; anything else is no call. */
bool carCallActive(const char *json);
/* Zero-initialized (static storage, as in the plugin) or reset(). */
class AppReturn {
public:
    void reset();
    void left(const char *app, ReturnKind kind, ReturnCause cause, uint64_t nowMs);
    /* Each poll. `busy`: the car needs the screen now (reverse, park assist, a
     * camera, a call); `ours`: the manager or an application of ours is on the
     * screen or opening. `blank` means our idle blank state is focused.
     * keyMs is the last native key. parentMs is the current parent focus
     * gain, zero when unfocused. Returns how the application in app() comes
     * back now, ReturnNone while it waits; it is then forgotten. */
    ReturnKind poll(uint64_t nowMs, bool busy, bool ours, bool blank, uint64_t keyMs = 0,
                    uint64_t parentMs = 0);
    /* Something else of ours took the screen: the driver's choice. */
    void cancel();
    bool pending() const {
        return kind_ != ReturnNone;
    }
    const char *app() const {
        return app_;
    }
    ReturnCause cause() const {
        return cause_;
    }

private:
    char app_[NBT_HOLD_APP_MAX + 1];
    ReturnKind kind_;
    ReturnCause cause_;
    uint64_t leftMs_, busyMs_, busySinceMs_, calmMs_;
    bool carSeen_, oursSeen_, driverChose_;
};
} // namespace gui
} // namespace nbt
#endif
