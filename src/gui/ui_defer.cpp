// SPDX-License-Identifier: MPL-2.0
// A press that came while the GUI waited only for a poll's answer, pressed again once it is
// answered (UiController::press, nextRequest).
#include "nbt/gui/ui_controller.hpp"

namespace nbt {
namespace gui {

/* Busy with polls only: nothing the user asked for is under way. */
bool UiController::pollBusy() const {
    auto poll = [](int kind) {
        return kind == R_NONE || kind == R_RUNNING || kind == R_SERVICES ||
               kind == R_PHONE_STATUS || kind == R_STATUS || kind == R_FILES_USB;
    };
    return inputBusy() && poll(queued) && poll(outstanding);
}

void UiController::replayDeferred(uint64_t nowMs) {
    if (!deferred || inputBusy()) {
        if (deferred && nowMs - deferredMs > kDeferMs) {
            deferred = false;
        }
        return;
    }
    deferred = false;
    if (screen == deferredScreen && focus == deferredFocus && viewSerial == deferredSerial &&
        nowMs - deferredMs <= kDeferMs && !stopping) {
        (void)press(deferredKey);
    }
}

} // namespace gui
} // namespace nbt
