// SPDX-License-Identifier: MPL-2.0
#include "nbt/storage/path_open.hpp"
#include "nbt/storage/phone_store.hpp"
#include <string.h>
#include <unistd.h>
namespace nbt {
namespace storage {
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
