// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/phone_ui.hpp"
#include "nbt/gui/autostart_ui.hpp"
#include "nbt/gui/files_ui.hpp"
#include "nbt/gui/language_ui.hpp"
#include "nbt/gui/reply_parser.hpp"
#include "nbt/gui/setup_ui.hpp"
#include "nbt/gui/shortcut_ui.hpp"
#include "nbt/gui/tools_ui.hpp"
#include "nbt/platform/unit.hpp"
#include "nbt/util.h"
#include <stdio.h>
#include <string.h>
namespace nbt {
namespace gui {
namespace {
/* The Connection value in the manager's settings as last loaded, or NULL
 * when they are not the ones on show. */
const char *connectionValue(const UiController &ui) {
    if (!ui.managerSettings()) {
        return NULL;
    }
    for (size_t i = 0; i < ui.settings.count; ++i) {
        if (!strcmp(ui.settings.items[i].key, "connection")) {
            return ui.settings.items[i].value;
        }
    }
    return NULL;
}
bool pairUsbShown(const UiController &ui) {
    const char *mode = connectionValue(ui);
    return platform::unit().usbPhones &&
           (!mode || !strcmp(mode, "auto") || !strcmp(mode, "usb"));
}
bool pairWifiShown(const UiController &ui) {
    const char *mode = connectionValue(ui);
    return !mode || !strcmp(mode, "auto") || !strcmp(mode, "wifi");
}
} // namespace
size_t pairMethodCount(const UiController &ui) {
    const size_t methods = (pairUsbShown(ui) ? 2u : 0u) + (pairWifiShown(ui) ? 1u : 0u);
    return methods ? methods : 1u; // Off: Back is the only row
}
int pairMethodAction(const UiController &ui, size_t focus) {
    if (pairUsbShown(ui) && focus == 0) {
        return 0; // USB
    }
    if (pairWifiShown(ui) && focus == (pairUsbShown(ui) ? 1u : 0u)) {
        return 1; // Wi-Fi
    }
    if (pairUsbShown(ui) && focus == (pairWifiShown(ui) ? 2u : 1u)) {
        return 2; // Release USB
    }
    return 3; // Back
}
bool connectionModeMessage(const char *reply, char *out, size_t size) {
    const char *mode = reply && !strncmp(reply, "ERR connection-", 15) ? reply + 15 : NULL;
    const TextId value = !mode                   ? kTextCount
                         : !strcmp(mode, "wifi") ? T_VALUE_WIFI_ONLY
                         : !strcmp(mode, "usb")  ? T_VALUE_USB_ONLY
                         : !strcmp(mode, "off")  ? T_VALUE_OFF
                                                 : kTextCount;
    if (value == kTextCount) {
        return false;
    }
    textf(out, size, T_CONNECTION_MODE_SET, text(value));
    return true;
}
bool connectionModeLine(const UiController &ui, char *out, size_t size) {
    const char *mode = connectionValue(ui);
    if (!mode || !strcmp(mode, "auto")) {
        return false;
    }
    char reply[32];
    snprintf(reply, sizeof(reply), "ERR connection-%s", mode);
    return connectionModeMessage(reply, out, size);
}
bool phonePress(UiController &ui, Key key) {
    if (setupPress(ui, key) || filesPress(ui, key)) {
        return true;
    }
    if (ui.screen == PairMethod) {
        const int action = pairMethodAction(ui, ui.focus);
        if (key == KeyBack || action == 3) {
            ui.go(Settings);
        } else if (action == 2) {
            ui.queued = R_PHONE_USB_OFF;
        } else {
            ui.phoneUsb = action == 0;
            if (ui.phoneUsb) {
                ui.queued = R_PHONE_OPEN;
            } else if (ui.hasWifi()) {
                ui.queued = R_PHONE_OPEN;
            } else {
                ui.pairRequested = 1;
                ui.queued = R_SESSION;
            }
        }
        return true;
    }
    if (ui.screen == Waiting) {
        if (key == KeyBack || ui.focus == 1) {
            ui.leaveSession(text(T_SESSION_CLOSED));
        } else {
            ui.go(PairMethod);
        }
        return true;
    }
    if (ui.screen == PhoneConfirm) {
        ui.queued = key == KeyBack || ui.focus == 0 ? R_PHONE_NO : R_PHONE_YES;
        return true;
    }
    if (ui.screen == Phones) {
        if (key == KeyBack || ui.focus >= ui.phoneCount) {
            ui.go(Settings);
        } else {
            ui.phoneSelected = ui.focus;
            ui.go(PhoneForget);
        }
        return true;
    }
    if (ui.screen == PhoneForget) {
        if (key == KeyBack || ui.focus == 0) {
            ui.go(Phones);
        } else {
            ui.queued = R_PHONE_FORGET;
        }
        return true;
    }
    return false;
}
bool phoneRequest(const UiController &ui, int kind, Request &request) {
    char *out = request.command;
    const size_t size = sizeof(request.command);
    switch (kind) {
    case R_PHONE_STATUS:
        snprintf(out, size, "PHONE STATUS");
        break;
    case R_PHONE_OPEN:
        snprintf(out, size, ui.phoneUsb ? "PHONE OPEN USB" : "PHONE OPEN");
        break;
    case R_PHONE_USB_OFF:
        snprintf(out, size, "PHONE USB OFF");
        break;
    case R_PHONE_YES:
    case R_PHONE_NO:
        snprintf(out, size, "PHONE %s %s", kind == R_PHONE_YES ? "YES" : "NO", ui.phoneAction);
        break;
    case R_PHONES:
        snprintf(out, size, "PHONE LIST");
        break;
    case R_PHONE_FORGET:
        if (ui.phoneSelected >= ui.phoneCount) {
            return false;
        }
        snprintf(out, size, "PHONE FORGET %s", ui.phoneIds[ui.phoneSelected]);
        break;
    default:
        return setupRequest(kind, request) || languageRequest(ui, kind, request) ||
               autostartRequest(ui, kind, request) || shortcutRequest(ui, kind, request) ||
               toolsRequest(ui, kind, request) || filesRequest(ui, kind, request) ||
               selfTestRequest(ui, kind, request);
    }
    return true;
}
int sessionReply(UiController &ui, const char *reply, uint64_t now) {
    if (ReplyParser::isError(reply)) {
        ui.pairRequested = 0;
        if (connectionModeMessage(reply, ui.detail, sizeof(ui.detail))) {
            ui.showResult(ui.detail, ""); // Connection USB only / Off, not a Wi-Fi fault
            return 0;
        }
        textf(ui.message, sizeof(ui.message),
              strcmp(reply, "ERR network-unavailable") ? T_CANNOT_OPEN_SESSION
                                                       : T_WIFI_UNAVAILABLE);
        return 0;
    }
    if (ReplyParser::parseSession(ui, reply)) {
        return -1;
    }
    ui.nextPollMs = now;
    ui.pairingDeadlineMs = now <= UINT64_MAX - kPairingMs ? now + kPairingMs : now;
    ui.pairingLeftS = kPairingMs / 1000u;
    ui.connected = 0;
    if (ui.pairRequested) { // from Settings: straight to the Wi-Fi code
        ui.pairRequested = 0;
        if (ui.hasWifi()) {
            ui.queued = R_PHONE_OPEN;
        } else {
            ui.showResult(text(T_CANNOT_PAIR), text(T_CAR_WIFI_UNAVAILABLE));
            ui.queued = R_CANCEL;
        }
    }
    return 0;
}
int phoneReply(UiController &ui, int kind, const char *reply, uint64_t now) {
    if (kind >= R_SETUP) {
        return setupReply(ui, kind, reply, now);
    }
    bool ok = true;
    if (kind == R_PHONE_STATUS) {
        ok = phoneParsePending(ui, reply);
        if (ok && ui.screen == Apps && !ui.queued && !ui.holding) {
            ui.queued = R_STATUS;
        }
    } else if (kind == R_PHONES) {
        if (ReplyParser::isError(reply)) {
            ui.showResult(text(T_CANNOT_READ_PHONES), "");
            return 0;
        }
        ok = phoneParseList(ui, reply);
        if (ok) {
            ui.go(Phones);
        }
    } else if (kind == R_PHONE_OPEN && !strcmp(reply, "OK")) {
        ui.go(Pairing);
        ui.pairingDeadlineMs = now + (ui.phoneUsb ? kPairingUsbMs : kPairingMs);
        ui.pairingLeftS = (ui.phoneUsb ? kPairingUsbMs : kPairingMs) / 1000;
    } else if (kind == R_PHONE_USB_OFF && !strcmp(reply, "OK")) {
        ui.go(Settings);
    } else if (kind == R_PHONE_FORGET && !strcmp(reply, "OK")) {
        ui.queued = R_PHONES;
    } else if (kind == R_PHONE_YES || kind == R_PHONE_NO) {
        if (!strcmp(reply, "OK paired") || !strcmp(reply, "OK removed") ||
            !strcmp(reply, "OK key-added") || !strcmp(reply, "OK key-removed") ||
            !strcmp(reply, "OK cancelled")) {
            ui.showResult(text(kind == R_PHONE_NO   ? T_REQUEST_REJECTED
                               : ui.phoneKey == 'k' ? T_KEY_ADDED
                               : ui.phoneKey == 'u' ? T_KEY_REMOVED
                               : ui.phonePair       ? T_PHONE_PAIRED
                                                    : T_APP_UNINSTALLED),
                          "");
        } else if (ReplyParser::isError(reply)) {
            ui.showResult(text(T_PHONE_ACTION_FAILED), text(T_RETRY_FROM_PHONE));
        } else {
            ok = false;
        }
        ui.phoneAction[0] = 0;
        ui.phoneKey = 0;
        ui.queued = R_CANCEL;
    } else if (connectionModeMessage(reply, ui.detail, sizeof(ui.detail))) {
        ui.showResult(ui.detail, "");
    } else if (!strcmp(reply, "ERR usb-busy")) {
        ui.showResult(text(T_USB_PHONE_BUSY), text(T_USB_PHONE_RELEASE));
    } else if (ReplyParser::isError(reply)) {
        ui.showResult(text(T_PHONE_ACTION_UNAVAILABLE), "");
    } else {
        ok = false;
    }
    if (ok) {
        return 0;
    }
    ui.fail(1, text(T_WORKER_PROTOCOL_ERROR));
    return -1;
}
} // namespace gui
} // namespace nbt
