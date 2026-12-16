// SPDX-License-Identifier: MPL-2.0
/* Settings > Pairing > Connection applied to the running worker and door:
 * a mode change drops the transports it forbids within about a second and
 * lets them start again when it allows them (docs/usb-phone-access.md). */
#include "nbt/firewall.h"
#include "nbt/log.h"
#include "nbt/worker/web.hpp"

#include <errno.h>

namespace nbt {
namespace worker {

storage::ConnectionMode WebServer::connectionMode(uint64_t nowMs) {
    if (nowMs >= nextModeMs_) {
        nextModeMs_ = nowMs + 1000;
        const storage::ConnectionMode mode = storage::PhoneStore(worker_.root()).connectionMode();
        if (mode != mode_) {
            mode_ = mode;
            nbt_logf("phone connection mode: %s", mode == storage::ConnectionMode::Wifi  ? "wifi"
                                                  : mode == storage::ConnectionMode::Usb ? "usb"
                                                  : mode == storage::ConnectionMode::Off ? "off"
                                                                                         : "auto");
            if (!storage::connectionAllowsWifi(mode)) {
                closeWifi();
            }
            if (!storage::connectionAllowsUsb(mode)) {
                const bool released = usbPaused_ && !usbEnabled_; // Release USB
                if (usbEnabled_) {
                    stopUsb();
                }
                if (!released) { // Release USB stays until reopening
                    usbPaused_ = true;
                    usbModeBlocked_ = true;
                }
            } else if (usbModeBlocked_) {
                usbModeBlocked_ = false;
                usbPaused_ = false;
                nextUsbMs_ = 0; // pollUsb starts it again
            }
        }
    }
    return mode_;
}

void WebServer::closeWifi() {
    bool opened = false;
    for (unsigned i = 0; i < kWebListeners; ++i) {
        Listener &l = listeners_[i];
        opened = opened || l.firewall || l.port;
        l.fd.reset();
        l.firewall = false;
        l.host[0] = l.bssid[0] = l.interface[0] = 0;
        l.port = 0;
    }
    if (opened && nbt_firewall_close_label(api_.door() ? "nbt-door" : "nbt-manager") < 0) {
        nbt_logf("firewall: cannot remove the session rule (errno %d)", errno);
    }
    for (unsigned i = 0; i < kWebClients; ++i) {
        if (!targets_[i][0] && clients_[i].valid()) { // Wi-Fi clients only
            clients_[i].closeClient(api_);
        }
    }
}

} // namespace worker
} // namespace nbt
