// SPDX-License-Identifier: MPL-2.0
#include "nbt/storage/car_identity.hpp"
#include "nbt/worker/web.hpp"
#include <stdio.h>
#include <utility>
namespace nbt {
namespace worker {
bool WebServer::startUsb() {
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
    return true;
}
void WebServer::stopUsb() {
    usbDetached(0);
    channel_.close();
    usb_.stop();
    usbEnabled_ = false;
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
}
} // namespace worker
} // namespace nbt
