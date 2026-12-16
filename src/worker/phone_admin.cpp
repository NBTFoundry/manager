// SPDX-License-Identifier: MPL-2.0
#include "nbt/storage/phone_store.hpp"
#include "nbt/worker/ipc_dispatcher.hpp"
#include "nbt/worker/phone_link.hpp"
#include <stdio.h>
#include <string.h>
namespace nbt {
namespace worker {
core::Status IpcDispatcher::handlePhone(const char *command, uint64_t now) {
    char output[1024] = {};
    storage::PhoneStore phones(root_);
    bool ok = false;
    if (!strcmp(command, "PHONE LIST")) {
        storage::Phone list[4];
        const int count = phones.list(list);
        if (count >= 0) {
            int n = snprintf(output, sizeof(output), "PHONES\t%d", count);
            size_t used = static_cast<size_t>(n);
            for (int i = 0; i < count && used < sizeof(output); ++i) {
                n = snprintf(output + used, sizeof(output) - used, "\t%s|%s", list[i].id,
                             list[i].name);
                if (n < 0 || static_cast<size_t>(n) >= sizeof(output) - used) {
                    return control_.respond("ERR phones\n");
                }
                used += static_cast<size_t>(n);
            }
            if (used + 2 <= sizeof(output)) {
                output[used++] = '\n';
                output[used] = 0;
                ok = true;
            }
        }
    } else if (!strncmp(command, "PHONE FORGET ", 13)) {
        ok = phones.remove(command + 13);
        storage::Phone left[4];
        if (ok && phones.list(left) == 0) {
            (void)phones.setUsbApple(false); // no phone left: iPhones are left to iDrive again
            web_.forgetApple();
        }
        if (ok) {
            snprintf(output, sizeof(output), "OK\n");
        }
    } else if (!strcmp(command, "PHONE USB OFF")) {
        web_.releaseUsb();
        ok = phones.setUsbEnabled(false);
        snprintf(output, sizeof(output), "OK\n");
    } else if (!strcmp(command, "PHONE OPEN USB") || !strcmp(command, "PHONE OPEN")) {
        // The mode forbids this transport: say which mode, not "USB busy" or a
        // Wi-Fi window no phone can reach (the car shows Connection is set to …).
        const storage::ConnectionMode mode = phones.connectionMode();
        const bool usb = !strcmp(command, "PHONE OPEN USB");
        if (usb ? !storage::connectionAllowsUsb(mode) : !storage::connectionAllowsWifi(mode)) {
            snprintf(output, sizeof(output), "ERR connection-%s\n",
                     storage::connectionModeCode(mode));
            return control_.respond(output);
        }
        if (usb && !web_.startUsb()) {
            return control_.respond("ERR usb-busy\n");
        }
        ok = web_.api().local(command, now, core::Span<char>(output, sizeof(output)));
    } else {
        ok = web_.api().local(command, now, core::Span<char>(output, sizeof(output)));
    }
    if (ok && !strcmp(command, "PHONE STATUS") && !strcmp(output, "PHONE\tnone\n") &&
        web_.api().usbPairingOpen(now) && web_.usbEnabled() && !web_.usbReady()) {
        snprintf(output, sizeof(output), "PHONE\tusb-wait\n");
    }
    // The title row's phone link rides on the GUI's poll (phone_link.hpp).
    if (ok && !strcmp(command, "PHONE STATUS")) {
        ok = phoneLinkAppend(output, sizeof(output),
                             phoneLink(web_.usbReady(), web_.api().wifiHeardMs(), now));
    }
    return control_.respond(ok ? output : "ERR phones\n");
}
} // namespace worker
} // namespace nbt
