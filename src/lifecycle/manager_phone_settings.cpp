// SPDX-License-Identifier: MPL-2.0
/* The manager's phone settings: Open from phone and Connection
 * (auto/wifi/usb/off; docs/usb-phone-access.md). */
#include "nbt/lifecycle/manager_settings.hpp"

#include "nbt/platform/unit.hpp"
#include "nbt/storage/phone_store.hpp"

#include <errno.h>
#include <string.h>

namespace nbt {
namespace lifecycle {

const char *managerConnectionDeclaration() {
    return platform::unit().usbPhones ? "connection|Connection|auto|auto,wifi,usb,off"
                                      : "connection|Connection|auto|auto,wifi,off";
}

int managerPhoneSettingSet(nbt_fs *fs, const char *key, const char *value) {
    storage::ManagedRoot root(*fs);
    storage::PhoneStore phones(root);
    if (!phones.initialize()) {
        return -1;
    }
    if (!strcmp(key, "connection")) {
        return phones.setConnectionModeCode(value) ? 0 : -1;
    }
    if (strcmp(value, "on") && strcmp(value, "off")) {
        errno = EINVAL;
        return -1;
    }
    return phones.setOpenEnabled(!strcmp(value, "on")) ? 0 : -1;
}

} // namespace lifecycle
} // namespace nbt
