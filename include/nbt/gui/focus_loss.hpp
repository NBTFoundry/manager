// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_GUI_FOCUS_LOSS_HPP
#define NBT_GUI_FOCUS_LOSS_HPP
#include "nbt/bridge_hold.h"
#include <stddef.h>
#include <stdint.h>
/* iDrive taking its screen back from the manager or from an application of
 * ours holding iDrive (the blank state 14 losing focus while it was shown),
 * written to the debug log in one line once iDrive's new screen is known, so
 * that a report from the car says what iDrive went to and why (a report on
 * 0.40.x: the manager and Gauges closed while driving, iDrive back on its
 * main screen, no popup, and the log could not say why):
 *
 *   focus lost (unasked): manager held 312.4 s; screen 50002 -> 523
 *   LT_Table_ID6L_Pad_Title app 0 "Menu"; speed 37 (0.4 s old); last key
 *   95.1 s before
 *
 * Screens are iDrive's state ids (hmi.graphicalContext `visibleContext`; the
 * plugin's own states are 50000 and up on NBTevo_Y21432J), with the layout,
 * application type and title iDrive gives for the new one. The cause is the
 * first that applies: the car needs the screen (reverse or park assist, a
 * camera or pairing screen, a call), a driver's key up to kFocusLossKeyMs
 * before (the capture shim's native keys: MENU, NAV, MEDIA, the
 * controller's), else unasked: iDrive by itself (a moving-car lock, a
 * warning, Bluetooth media); "unknown" without the capture shim's keys. The
 * speed is the last one the plugin had at the loss; the screens' names are
 * iDrive's, the numbers differ between firmwares. Not logged: the plugin's
 * own release (event 51) and BACK (iDrive on the parent state 15 at once,
 * the hold goes on). At most one line per
 * kFocusLossGapMs; the next says how many were left out. Plugin-safe: no heap,
 * no STL; zero-initialized (static storage) or FocusLoss(). */
namespace nbt {
namespace gui {
const uint64_t kFocusLossWaitMs = 1500; // the new screen: one or two context reports later
const uint64_t kFocusLossKeyMs = 1500;
const uint64_t kFocusLossBackMs = 500; // iDrive on the parent state this soon: BACK
const uint64_t kFocusLossOursMs = 2000;
const uint64_t kFocusLossGapMs = 10000;
/* An hmi.graphicalContext value: the context number and, cut to these sizes,
 * `widgetType`, `menuTitle` (non-ASCII as '?', phoneCarText) and `appType`. */
struct ScreenInfo {
    int context; // -1 unknown
    int appType; // -1 unknown
    char widget[33];
    char title[25];
};
/* False, with `out` cleared (context and appType -1), when `json` is no such value. */
bool screenInfoRead(const char *json, ScreenInfo &out);
/* What the plugin knows of the car when iDrive took its state. */
struct FocusLossCar {
    bool speedKnown;
    unsigned speed;
    uint64_t speedMs; // when that speed came
};
class FocusLoss {
public:
    /* Each poll: iDrive's visible context (-1 unknown); the capture shim's
     * last native key and Bluetooth media update (0 none), `keysKnown` while
     * the shim reports. */
    void observe(int context, bool keysKnown, uint64_t keyMs, uint64_t mediaMs);
    void gained(uint64_t nowMs);
    /* The state lost focus while shown. `who`: "manager" or the application
     * holding iDrive. */
    void lost(uint64_t nowMs, const char *who, const FocusLossCar &car);
    /* Lost while nothing of ours was shown on it. */
    void forget();
    void parent(uint64_t nowMs);   // iDrive on the parent state 15
    void released(uint64_t nowMs); // the plugin sent its release event (51)
    /* Each poll: true when a line is due, written to `out`. `need`: why the
     * car needs the screen now (phone_runtime.hpp), else NULL; `shown`:
     * iDrive's screen now. */
    bool poll(uint64_t nowMs, const char *need, const ScreenInfo &shown, char *out, size_t size);

private:
    bool keyBefore(uint64_t ms, uint64_t within) const;
    char who_[NBT_HOLD_APP_MAX + 1];
    FocusLossCar car_;
    uint64_t gainedMs_, lostMs_, regainedMs_, releasedMs_, keyMs_, mediaMs_, loggedMs_;
    int held_, from_; // the context seen while the state had focus; at the loss
    unsigned skipped_;
    bool focused_, pending_, heldSeen_, fromSeen_, keysKnown_;
};
} // namespace gui
} // namespace nbt
#endif
