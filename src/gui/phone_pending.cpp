// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/phone_ui.hpp"
#include "nbt/util.h"
#include <string.h>
namespace nbt {
namespace gui {
bool phoneParseList(UiController &ui, const char *reply) {
    if (strncmp(reply, "PHONES\t", 7) || reply[7] < '0' || reply[7] > '4' ||
        (reply[8] && reply[8] != '\t')) {
        return false;
    }
    const size_t count = static_cast<size_t>(reply[7] - '0');
    const char *p = reply + 8;
    for (size_t i = 0; i < count; ++i) {
        if (*p++ != '\t' || strlen(p) < 66 || p[64] != '|') {
            return false;
        }
        memcpy(ui.phoneIds[i], p, 64);
        ui.phoneIds[i][64] = 0;
        unsigned char decoded[32];
        if (nbt_hex_decode(ui.phoneIds[i], decoded, 32)) {
            return false;
        }
        p += 65;
        const size_t n = strcspn(p, "\t");
        if (!n || n > 32) {
            return false;
        }
        memcpy(ui.phoneNames[i], p, n);
        ui.phoneNames[i][n] = 0;
        p += n;
    }
    if (*p) {
        return false;
    }
    ui.phoneCount = count;
    return true;
}
namespace {
bool parsePending(UiController &ui, const char *reply);
}
bool phoneParsePending(UiController &ui, const char *reply) {
    // The worker ends each reply with the phone's link (an older one did not).
    const char *field = strrchr(reply, '\t');
    if (!field || strncmp(field, "\tlink=", 6)) {
        return parsePending(ui, reply);
    }
    const char *link = field + 6;
    const int value = !strcmp(link, "usb")    ? PhoneLinkUsb
                      : !strcmp(link, "wifi") ? PhoneLinkWifi
                      : !strcmp(link, "none") ? PhoneLinkNone
                                              : PhoneLinkUnknown;
    char bare[256];
    const size_t length = static_cast<size_t>(field - reply);
    if (value == PhoneLinkUnknown || length >= sizeof(bare)) {
        return false;
    }
    ui.phoneLink = value;
    memcpy(bare, reply, length);
    bare[length] = 0;
    return parsePending(ui, bare);
}
namespace {
bool parsePending(UiController &ui, const char *reply) {
    // "busy": nothing to confirm, a phone's transfer or archive under way.
    ui.phoneBusy = !strcmp(reply, "PHONE\tbusy");
    if (!strcmp(reply, "PHONE\tusb-wait")) {
        if (ui.phoneUsb && ui.screen == PhoneConfirm && ui.phoneAction[0]) {
            ui.phoneAction[0] = 0;
            ui.phoneKey = 0;
            if (ui.clockMs < ui.pairingDeadlineMs) {
                ui.go(Pairing);
            } else {
                ui.showResult(text(T_PHONE_REQUEST_ENDED), text(T_RETRY_FROM_PHONE));
            }
        }
        return true; // background availability never creates a main-menu dialog
    }
    if (ui.phoneBusy || !strcmp(reply, "PHONE\tnone")) {
        if (ui.phoneAction[0] && (ui.screen == PhoneConfirm || ui.screen == Uninstall)) {
            ui.phoneAction[0] = 0;
            ui.phoneKey = 0;
            if (ui.phoneUsb && ui.screen == PhoneConfirm && ui.clockMs < ui.pairingDeadlineMs) {
                ui.go(Pairing);
            } else {
                ui.showResult(text(T_PHONE_REQUEST_ENDED), text(T_RETRY_FROM_PHONE));
            }
        }
        return true;
    }
    char copy[256];
    if (strlen(reply) >= sizeof(copy)) {
        return false;
    }
    strcpy(copy, reply);
    char *fields[6];
    fields[0] = copy;
    size_t count = 1;
    for (char *p = copy; *p; ++p) {
        if (*p == '\t') {
            if (count == 6) {
                return false;
            }
            *p = 0;
            fields[count++] = p + 1;
        }
    }
    unsigned char id[16];
    if (count < 5 || strcmp(fields[0], "PHONE") || nbt_hex_decode(fields[2], id, 16) ||
        !fields[3][0] || strlen(fields[3]) > 32) {
        return false;
    }
    const char key = !strcmp(fields[1], "key") ? 'k' : !strcmp(fields[1], "unkey") ? 'u' : 0;
    if (key) {
        // PHONE\t<key|unkey>\t<action>\t<phone>\t<key name>\t<fingerprint>
        if (count != 6 || !fields[4][0] || strlen(fields[4]) > 32 || strlen(fields[5]) != 19) {
            return false;
        }
        if (!strcmp(ui.phoneAction, fields[2])) {
            return true;
        }
        strcpy(ui.phoneAction, fields[2]);
        strcpy(ui.phoneName, fields[3]);
        strcpy(ui.keyName, fields[4]);
        strcpy(ui.keyPrint, fields[5]);
        ui.phonePair = false;
        ui.phoneKey = key;
        ui.go(PhoneConfirm);
        return true;
    }
    const bool pair = !strcmp(fields[1], "pair");
    if (count != 5 || (!pair && strcmp(fields[1], "remove"))) {
        return false;
    }
    if (pair) {
        if (strcmp(fields[4], "usb") &&
            (strlen(fields[4]) != 6 || strspn(fields[4], "0123456789") != 6)) {
            return false;
        }
        if (ui.screen != Pairing && ui.screen != PhoneConfirm) {
            return true;
        }
    } else if (!nbt_token_valid(fields[4], 48, 0) || !strcmp(fields[4], "manager")) {
        return false;
    }
    if (!strcmp(ui.phoneAction, fields[2])) {
        return true;
    }
    strcpy(ui.phoneAction, fields[2]);
    strcpy(ui.phoneName, fields[3]);
    ui.phonePair = pair;
    ui.phoneKey = 0;
    if (pair) {
        ui.phoneUsb = !strcmp(fields[4], "usb");
        strcpy(ui.phoneCode, ui.phoneUsb ? "" : fields[4]);
        ui.go(PhoneConfirm);
    } else {
        strcpy(ui.phoneApp, fields[4]);
        strcpy(ui.settingsApp, fields[4]);
        ui.go(Uninstall);
    }
    return true;
}
} // namespace
} // namespace gui
} // namespace nbt
