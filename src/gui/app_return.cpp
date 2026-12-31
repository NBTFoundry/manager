// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/app_return.hpp"
#include "nbt/gui/focus_loss.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace nbt {
namespace gui {
const char *appReturnPath() {
#ifdef NBT_TESTING
    const char *path = getenv("NBT_TEST_APP_RETURN");
    if (path) {
        return path;
    }
#endif
    return kAppReturnPath;
}
bool returnNoteWaitOver(uint64_t asideMs, uint64_t now) {
    return now > asideMs && now - asideMs > kReturnNoteMs;
}
bool carCallActive(const char *json) {
    const char *p = json ? strstr(json, "\"state\":") : NULL;
    if (!p) {
        return false;
    }
    p += 8;
    bool digits = false, nonzero = false;
    for (; *p >= '0' && *p <= '9'; ++p) {
        digits = true;
        nonzero = nonzero || *p != '0';
    }
    return digits && nonzero && (*p == '}' || *p == ',');
}
void AppReturn::reset() {
    app_[0] = 0;
    kind_ = ReturnNone;
    cause_ = ReturnForCar;
    leftMs_ = busyMs_ = busySinceMs_ = calmMs_ = maybeSeenMs_ = maybeFreeMs_ = 0;
    carSeen_ = oursSeen_ = driverChose_ = wasBusy_ = false;
}
void AppReturn::left(const char *app, ReturnKind kind, ReturnCause cause, uint64_t now) {
    if (!app || !app[0] || strlen(app) > NBT_HOLD_APP_MAX || kind == ReturnNone) {
        return;
    }
    snprintf(app_, sizeof(app_), "%s", app);
    kind_ = kind;
    cause_ = cause;
    leftMs_ = now;
    oursSeen_ = driverChose_ = false;
    // The car needed the screen at most kReturnSettleMs before: that explains it.
    carSeen_ = busyMs_ && busyMs_ + kReturnSettleMs >= now;
}
void AppReturn::cancel() {
    app_[0] = 0;
    kind_ = ReturnNone;
}
// The key came after the application left, or just before: it is why it left.
bool AppReturn::chose(uint64_t keyMs) const {
    return keyMs && (keyMs >= leftMs_ || leftMs_ - keyMs <= kFocusLossKeyMs);
}
ReturnKind AppReturn::poll(uint64_t now, bool busy, bool ours, bool blank, uint64_t choiceMs,
                           uint64_t parentMs, uint64_t maybeMs) {
    // A number key over iDrive's call screen or a camera view (seen at this poll
    // or the one before) chose no screen: the car had it.
    if (maybeMs > maybeSeenMs_) {
        maybeSeenMs_ = maybeMs;
        if (!busy && !wasBusy_) {
            maybeFreeMs_ = maybeMs;
        }
    }
    wasBusy_ = busy;
    if (busy) {
        busySinceMs_ = busySinceMs_ ? busySinceMs_ : now;
        busyMs_ = now;
        calmMs_ = 0;
    } else {
        busySinceMs_ = 0;
        calmMs_ = calmMs_ ? calmMs_ : now;
    }
    if (kind_ == ReturnNone) {
        return ReturnNone;
    }
    const uint64_t since = now > leftMs_ ? now - leftMs_ : 0;
    if (since > (kind_ == ReturnShown ? kReturnShownMs : kReturnHeldMs)) {
        cancel();
        return ReturnNone;
    }
    // MENU or a mode key overrides an inferred return, even if a camera opens
    // afterwards or the capture disappears before the camera closes.
    if (chose(choiceMs) || chose(maybeFreeMs_)) {
        driverChose_ = true;
    }
    if (busy && busySinceMs_ <= leftMs_ + kReturnLateMs) {
        carSeen_ = true; // a call's state can come after iDrive's call screen
    }
    // iDrive back on our empty state under the camera or the call: the application
    // is due once that ends, even when iDrive was sent on meanwhile (left_over.hpp).
    if (busy && !ours && (blank || parentMs > leftMs_)) {
        carSeen_ = true;
    }
    if (ours) {
        oursSeen_ = true;
        return ReturnNone;
    }
    if (busy) {
        return ReturnNone;
    }
    bool due = blank;
    if (cause_ == ReturnForManager) {
        due = due || oursSeen_;
    } else if (!driverChose_) {
        // iDrive can restore our inert parent after an interruption without
        // ever signalling a call or camera. Ignore focus from the old entry.
        due = due || parentMs > leftMs_ ||
              (carSeen_ && now >= calmMs_ && now - calmMs_ >= kReturnCalmMs);
    }
    if (!due) {
        return ReturnNone;
    }
    const ReturnKind kind = kind_;
    kind_ = ReturnNone; // app() stays until the next left()
    return kind;
}
} // namespace gui
} // namespace nbt
