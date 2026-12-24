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
    leftMs_ = busyMs_ = busySinceMs_ = calmMs_ = 0;
    carSeen_ = oursSeen_ = driverChose_ = false;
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
ReturnKind AppReturn::poll(uint64_t now, bool busy, bool ours, bool blank, uint64_t keyMs,
                           uint64_t parentMs) {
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
    // A native navigation key overrides an inferred return, even if a camera
    // opens afterwards or the capture disappears before the camera closes.
    if (keyMs && (keyMs >= leftMs_ || leftMs_ - keyMs <= kFocusLossKeyMs)) {
        driverChose_ = true;
    }
    if (busy && busySinceMs_ <= leftMs_ + kReturnLateMs) {
        carSeen_ = true; // a call's state can come after iDrive's call screen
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
