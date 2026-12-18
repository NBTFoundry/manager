// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/screen_motion.hpp"

#include "nbt/gui/status_update.hpp"

namespace nbt {
namespace gui {

int screenDepth(const UiController &ui) {
    switch (ui.screen) {
    case Loading:
    case Apps:
    case Restarting:
        return 0;
    case Review: // an install's screens are one place: its card stays put
    case Progress:
    case Result:
    case Error:
    case Waiting:
    case SettingsSections:
        return 1;
    case Settings: // the manager's are a section's, an application's its own
        return ui.managerSettings() ? 2 : 1;
    case Shortcuts:
        return 2;
    case Choice:
    case LanguagePick:
    case Uninstall:
    case Files:
    case Status:
    case Tools:
    case SelfTest:
    case ShortcutPick:
    case PairMethod:
    case Phones:
        return 3;
    case FileDelete:
    case UsbFiles:
    case GamepadTest:
    case SshConfirm:
    case SelfTestRun:
    case SelfTestAsk:
    case SelfTestResults:
    case Pairing:
    case PhoneForget:
        return 4;
    case PhoneConfirm: // a question, over whatever showed
    case RestartIdrive:
        return 5;
    }
    return 0;
}

bool resultCloses(const UiController &ui) {
    return ui.screen == Result && !ui.resultKind && !ui.resultStay &&
           ui.status.state == W_INSTALLED && !runPending(ui);
}

bool resultCloseDue(const UiController &ui, uint64_t nowMs) {
    return resultCloses(ui) && nowMs >= ui.resultSinceMs + kResultCloseMs;
}

void screenMotion(const UiController &ui, UiView &view) {
    view.depth = screenDepth(ui);
    // Whole seconds left: the bar glides from one to the next (the kit).
    if (ui.screen == Pairing && ui.pairingLeftS) {
        const unsigned total = (ui.phoneUsb ? kPairingUsbMs : kPairingMs) / 1000u;
        const unsigned left = ui.pairingLeftS - 1;
        view.countdown = left >= total ? 100 : static_cast<int>(left * 100u / total);
    } else if (resultCloses(ui)) {
        const uint64_t spent = ui.clockMs > ui.resultSinceMs ? ui.clockMs - ui.resultSinceMs : 0;
        const unsigned total = kResultCloseMs / 1000u;
        const unsigned left =
            spent >= kResultCloseMs ? 0 : static_cast<unsigned>((kResultCloseMs - spent) / 1000u);
        view.countdown = static_cast<int>(left * 100u / total);
    }
}

} // namespace gui
} // namespace nbt
