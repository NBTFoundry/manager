// SPDX-License-Identifier: MPL-2.0
#include "nbt/autostart.h"
#include "nbt/storage/car_identity.hpp"
#include "nbt/transaction.h"
#include "nbt/util.h"
#include "nbt/worker/web.hpp"
#include <stdio.h>
#include <utility>
namespace nbt {
namespace worker {
namespace {
const uint64_t kAccessoryStartupMs = 5000; // the detached host acquires first
}

bool WebServer::startUsb() {
    usbPaused_ = false;
    char id[33];
    if (api_.door() || !storage::carIdentity(worker_.root().legacy(), id) || !usb_.start(id)) {
        return false;
    }
    snprintf(usbTarget_, sizeof(usbTarget_), "usb:%s:worker", id);
    storage::PhoneStore phones(worker_.root());
    if (!phones.setUsbEnabled(true)) {
        usb_.stop();
        return false;
    }
    usbEnabled_ = true;
    appleSaved_ = phones.usbApple();
    return true;
}
void WebServer::stopUsb() {
    usbPaused_ = true; // Release USB applies until Add Phone USB or the next opening
    usbDetached(0);
    channel_.close();
    usb_.stop();
    usbEnabled_ = false;
}
void WebServer::yieldUsbForApp(const char *app, uint64_t now) {
    if (!usbEnabled_ || !usesAccessory(app)) {
        return;
    }
    stopUsb();
    usbPaused_ = false;
    nextUsbMs_ = now + kAccessoryStartupMs;
}
bool WebServer::usesAccessory(const char *app) {
    nbt_installed record;
    return !nbt_tx_installed(worker_.root().legacy(), app, &record) &&
           (nbt_bridge_cap_has(record.bridge.uses, "accessory") ||
            nbt_bridge_cap_has(record.bridge.optional, "accessory"));
}
void WebServer::hostStarting(void *self, const char *app) {
    WebServer &web = *static_cast<WebServer *>(self);
    uint64_t now = 0;
    if (!web.usbEnabled_ || nbt_monotonic_ms(&now) || !web.usesAccessory(app)) {
        return;
    }
    web.usb_.stop(); // reported as lost: the next pollUsb() closes the channel and its requests
    web.usbEnabled_ = false;
    web.usbPaused_ = false;
    web.nextUsbMs_ = now + kAccessoryStartupMs;
}
void WebServer::yieldUsbForAutostart(uint64_t now) {
    char apps[NBT_APP_LIST_MAX][NBT_APP_NAME_MAX + 1];
    const int count = nbt_fs_list_apps(worker_.root().legacy(), apps);
    for (int i = 0; i < count; ++i) {
        nbt_autostart state;
        if (!nbt_autostart_load(worker_.root().legacy(), apps[i], &state) && state.enabled &&
            state.failures < NBT_AUTOSTART_FAILURE_LIMIT) {
            yieldUsbForApp(apps[i], now);
        }
    }
}
void WebServer::usbDetached(uint64_t now) {
    // Buffered bytes on an old socket must never finish a proposal after re-handshake.
    for (unsigned i = 0; i < kWebClients; ++i) {
        if (targets_[i][0] && clients_[i].valid()) {
            clients_[i].closeClient(api_);
        }
    }
    api_.usbDetached(now);
}
void WebServer::pollUsb(uint64_t now) {
    if (!api_.door() && !usbEnabled_ && !usbPaused_ && now >= nextUsbMs_) {
        (void)startUsb();
        nextUsbMs_ = now + 30000;
    }
    usb_.allowApple(usbEnabled_ && (appleSaved_ || api_.usbPairingOpen(now)));
    if (usb_.takeLost()) {
        channel_.close();
        usbDetached(now);
    }
    core::UniqueFd fd = usb_.takeStream();
    if (fd.valid()) {
        channel_.attach(std::move(fd), usbTarget_, now);
    }
    const bool active = channel_.active();
    channel_.poll(*this, now);
    if (active && !channel_.active()) {
        usbDetached(now);
    }
    // The phone app answered on an iPhone: iPhones are opened from now on.
    if (!appleSaved_ && channel_.ready() && usb_.apple()) {
        storage::PhoneStore phones(worker_.root());
        appleSaved_ = phones.setUsbApple(true);
    }
}
} // namespace worker
} // namespace nbt
