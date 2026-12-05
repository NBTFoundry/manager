// SPDX-License-Identifier: MPL-2.0
// Transport hints are separate from trust records: rollback keeps every paired key.
#include "nbt/storage/path_open.hpp"
#include "nbt/storage/phone_store.hpp"
#include "nbt/util.h"
#include <errno.h>
#include <string.h>
#include <unistd.h>
namespace nbt {
namespace storage {
namespace {
const char kUsbOnlyHeader[] = "NBTUSBONLY1\n";
const size_t kUsbOnlyHeaderSize = sizeof(kUsbOnlyHeader) - 1;
const size_t kUsbOnlySize = kUsbOnlyHeaderSize + 4 * 65 + 1;
} // namespace
int PhoneStore::usbOnly(char ids[4][65]) {
    core::Result<core::UniqueFd> fd =
        root_.open(NBT_FS_PHONE_USB_ONLY, "manager", NULL, NBT_FS_READ);
    if (!fd.ok()) {
        return errno == ENOENT ? 0 : -1;
    }
    char text[kUsbOnlySize];
    size_t used = 0;
    for (;;) {
        const ssize_t n = ::read(fd.value().get(), text + used, sizeof(text) - used);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n < 0 || (n > 0 && used + static_cast<size_t>(n) == sizeof(text))) {
            return -1;
        }
        if (!n) {
            break;
        }
        used += static_cast<size_t>(n);
    }
    if (used < kUsbOnlyHeaderSize || memcmp(text, kUsbOnlyHeader, kUsbOnlyHeaderSize) ||
        (used - kUsbOnlyHeaderSize) % 65) {
        return -1;
    }
    const size_t count = (used - kUsbOnlyHeaderSize) / 65;
    if (count > 4) {
        return -1;
    }
    for (size_t i = 0; i < count; ++i) {
        const char *entry = text + kUsbOnlyHeaderSize + i * 65;
        if (entry[64] != '\n') {
            return -1;
        }
        memcpy(ids[i], entry, 64);
        ids[i][64] = 0;
        unsigned char bytes[32];
        if (nbt_hex_decode(ids[i], bytes, sizeof(bytes))) {
            return -1;
        }
        for (size_t j = 0; j < i; ++j) {
            if (!strcmp(ids[j], ids[i])) {
                return -1;
            }
        }
    }
    return static_cast<int>(count);
}
int PhoneStore::wifiCount() {
    Phone phones[4];
    char ids[4][65];
    const int count = list(phones), usb = usbOnly(ids);
    if (count < 0 || usb < 0) {
        return -1;
    }
    int wifi = count;
    for (int i = 0; i < count; ++i) {
        for (int j = 0; j < usb; ++j) {
            if (!strcmp(phones[i].id, ids[j])) {
                --wifi;
            }
        }
    }
    return wifi;
}
bool PhoneStore::setWifi(const char *id, bool wifi) {
    char ids[4][65], text[kUsbOnlySize] = {};
    memcpy(text, kUsbOnlyHeader, kUsbOnlyHeaderSize);
    Phone phones[4];
    const int usb = usbOnly(ids), count = list(phones);
    if (usb < 0 || count < 0) {
        return false;
    }
    size_t used = kUsbOnlyHeaderSize;
    bool changed = false;
    for (int j = 0; j < usb; ++j) {
        if (!strcmp(ids[j], id)) {
            changed = true;
            continue;
        }
        bool present = false;
        for (int i = 0; i < count; ++i) {
            present = present || !strcmp(phones[i].id, ids[j]);
        }
        if (present) {
            memcpy(text + used, ids[j], 64);
            used += 64;
            text[used++] = '\n';
        } else {
            changed = true;
        }
    }
    if (!wifi) {
        if (used + 65 >= sizeof(text)) {
            return false;
        }
        memcpy(text + used, id, 64);
        used += 64;
        text[used++] = '\n';
        changed = true;
    }
    text[used] = 0;
    return !changed || replace(NBT_FS_PHONE_USB_ONLY_NEXT, NBT_FS_PHONE_USB_ONLY, NULL, text);
}
bool PhoneStore::rememberWifi(const char *id) {
    char ids[4][65];
    const int usb = usbOnly(ids);
    if (usb < 0) {
        return false;
    }
    bool needed = false;
    for (int i = 0; i < usb; ++i) {
        needed = needed || !strcmp(ids[i], id);
    }
    if (!needed) {
        return true;
    }
    core::UniqueFd lock(
        SafePathOpen::lockNonBlocking(root_.legacy(), NBT_FS_PHONES_LOCK, "manager"));
    Phone phone;
    return lock.valid() && find(id, phone) && setWifi(id, true);
}
} // namespace storage
} // namespace nbt
