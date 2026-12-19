// SPDX-License-Identifier: MPL-2.0
#include "nbt/storage/path_open.hpp"
#include "nbt/storage/phone_store.hpp"
#include <stdio.h>
#include <string.h>
#include <unistd.h>
namespace nbt {
namespace storage {
const char *connectionModeCode(ConnectionMode mode) {
    switch (mode) {
    case ConnectionMode::Wifi:
        return "wifi";
    case ConnectionMode::Usb:
        return "usb";
    case ConnectionMode::Off:
        return "off";
    case ConnectionMode::Auto:
        return "auto";
    }
    return "auto";
}
bool connectionModeParse(const char *code, ConnectionMode &mode) {
    if (!code) {
        return false;
    }
    for (int i = 0; i < 4; ++i) {
        const ConnectionMode candidate = static_cast<ConnectionMode>(i);
        if (!strcmp(code, connectionModeCode(candidate))) {
            mode = candidate;
            return true;
        }
    }
    return false;
}
ConnectionMode PhoneStore::connectionMode() {
    core::Result<core::UniqueFd> fd =
        root_.open(NBT_FS_PHONE_CONNECTION, "manager", NULL, NBT_FS_READ);
    char text[6] = {};
    if (!fd.ok()) {
        return ConnectionMode::Auto;
    }
    const ssize_t n = ::read(fd.value().get(), text, sizeof(text));
    if (n == 5 && !memcmp(text, "wifi\n", 5)) {
        return ConnectionMode::Wifi;
    }
    if (n == 4 && !memcmp(text, "usb\n", 4)) {
        return ConnectionMode::Usb;
    }
    if (n == 4 && !memcmp(text, "off\n", 4)) {
        return ConnectionMode::Off;
    }
    return ConnectionMode::Auto; // "auto\n", absent or anything else
}
bool PhoneStore::setConnectionMode(ConnectionMode mode) {
    if (connectionMode() == mode) {
        return true;
    }
    core::UniqueFd lock(
        SafePathOpen::lockNonBlocking(root_.legacy(), NBT_FS_PHONES_LOCK, "manager"));
    char text[6];
    const int n = snprintf(text, sizeof(text), "%s\n", connectionModeCode(mode));
    return n > 0 && lock.valid() &&
           replace(NBT_FS_PHONE_CONNECTION_NEXT, NBT_FS_PHONE_CONNECTION, NULL, text);
}
bool PhoneStore::setConnectionModeCode(const char *code) {
    ConnectionMode mode;
    return connectionModeParse(code, mode) && setConnectionMode(mode);
}
bool PhoneStore::usbEnabled() {
    core::Result<core::UniqueFd> fd = root_.open(NBT_FS_PHONE_USB, "manager", NULL, NBT_FS_READ);
    char text[4] = {};
    return fd.ok() && ::read(fd.value().get(), text, sizeof(text)) == 3 && !memcmp(text, "on\n", 3);
}
bool PhoneStore::setUsbEnabled(bool on) {
    if (usbEnabled() == on) {
        return true; // every opening asks: the flash is written only on a change
    }
    core::UniqueFd lock(
        SafePathOpen::lockNonBlocking(root_.legacy(), NBT_FS_PHONES_LOCK, "manager"));
    return lock.valid() &&
           replace(NBT_FS_PHONE_USB_NEXT, NBT_FS_PHONE_USB, NULL, on ? "on\n" : "off\n");
}
bool PhoneStore::usbApple() {
    core::Result<core::UniqueFd> fd =
        root_.open(NBT_FS_PHONE_USB_APPLE, "manager", NULL, NBT_FS_READ);
    char text[4] = {};
    return fd.ok() && ::read(fd.value().get(), text, sizeof(text)) == 3 && !memcmp(text, "on\n", 3);
}
bool PhoneStore::setUsbApple(bool on) {
    if (usbApple() == on) {
        return true;
    }
    core::UniqueFd lock(
        SafePathOpen::lockNonBlocking(root_.legacy(), NBT_FS_PHONES_LOCK, "manager"));
    return lock.valid() && replace(NBT_FS_PHONE_USB_APPLE_NEXT, NBT_FS_PHONE_USB_APPLE, NULL,
                                   on ? "on\n" : "off\n");
}
} // namespace storage
} // namespace nbt
