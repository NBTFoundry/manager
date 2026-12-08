// SPDX-License-Identifier: MPL-2.0
/* The worker commands the GUI's requests send (PROTOCOL.md); the phone's are
 * phoneRequest's (phone_ui.hpp). */
#include "nbt/gui/ui_controller.hpp"

#include <stdio.h>

namespace nbt {
namespace gui {

int UiController::formatCommand(int kind, char *command, size_t size) {
    int n = 0;
    switch (kind) {
    case R_LIST:
        n = snprintf(command, size, "LIST");
        break;
    case R_RUNNING:
        n = snprintf(command, size, "RUNNING status");
        break;
    case R_SERVICES:
        n = snprintf(command, size, "SERVICES");
        break;
    case R_STATUS:
        n = snprintf(command, size, "STATUS");
        break;
    case R_PROGRESS:
        n = snprintf(command, size, "PROGRESS");
        break;
    case R_BATCH:
        n = snprintf(command, size, "BATCH");
        break;
    case R_CANCEL:
        n = snprintf(command, size, "CANCEL");
        break;
    case R_START:
        n = snprintf(command, size, "START %s", target);
        break;
    case R_SETTINGS:
        n = snprintf(command, size, "SETTINGS %s live", settingsApp);
        break;
    case R_SET:
        if (settingIndex >= settings.count) {
            return -1;
        }
        n = snprintf(command, size, "SET %s %s %s", settingsApp, settings.items[settingIndex].key,
                     settingValue);
        break;
    case R_STOP:
    case R_REMOVE:
        n = snprintf(command, size, "%s %s%s", kind == R_STOP ? "STOP" : "REMOVE", target,
                     (kind == R_STOP && faultStop) ? " fault" : "");
        if (kind == R_STOP) {
            faultStop = 0;
        }
        break;
    case R_UNBLOCK:
        n = snprintf(command, size, "UNBLOCK %s", settingsApp);
        break;
    case R_SESSION:
        n = snprintf(command, size, "SESSION %s %u", interfaceName, port);
        break;
    case R_APPROVE:
        n = snprintf(command, size, "APPROVE %s normal", review.digest);
        break;
    default:
        return -1;
    }
    if (n < 0 || static_cast<size_t>(n) >= size) {
        command[0] = 0;
        return -1;
    }
    return 0;
}

} // namespace gui
} // namespace nbt
