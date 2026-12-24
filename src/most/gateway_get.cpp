// SPDX-License-Identifier: MPL-2.0
#include "nbt/most/gateway_get.hpp"

#include "nbt/log.h"

namespace nbt {
namespace most {
namespace {

const uint16_t kVehicleKey = 0x0500; // FBlock 05, instance 00
const uint8_t kOpGet = 1;            // docs/most-bridge.md: Set 0, Get 1
const uint16_t kRingFirst = 0x0100, kRingLast = 0x4fff, kBroadcast = 0xffff;

int slot(uint16_t fkt) {
    return fkt == 0xc02 ? 0 : fkt == 0xc09 ? 1 : -1;
}

} // namespace

uint16_t gatewayDestination(const nbt_most_wire_message &message,
                            const nbt_most_wire_entry *registry, size_t count) {
    if (message.fblock != 0x05 || message.inst != 0x00 || slot(message.fkt) < 0 ||
        message.op != kOpGet || message.length != 0 || !registry) {
        return 0;
    }
    for (size_t i = 0; i < count; ++i) {
        const uint16_t address = registry[i].address;
        if (registry[i].key == kVehicleKey && (address < kRingFirst || address > kRingLast) &&
            address != kBroadcast && address != 0 && (!message.dst || message.dst == address)) {
            return address;
        }
    }
    return 0;
}

GatewayGets::GatewayGets() : askedMs_(), asked_(), loggedMs_(0), logged_(false) {
}

bool GatewayGets::allow(uint16_t fkt, uint64_t now, const char *client) {
    const int i = slot(fkt);
    if (i < 0 || (asked_[i] && now >= askedMs_[i] && now - askedMs_[i] < kGatewayGetMs) ||
        (asked_[i] && now < askedMs_[i])) {
        return false;
    }
    asked_[i] = true;
    askedMs_[i] = now;
    if (!logged_ || now < loggedMs_ || now - loggedMs_ >= kGatewayLogMs) {
        logged_ = true;
        loggedMs_ = now;
        nbt_logf("MOST %s: read-only Get of 05.00.%03X to the gateway (at most 1/s; logged once a "
                 "minute)",
                 client ? client : "?", static_cast<unsigned>(fkt));
    }
    return true;
}

} // namespace most
} // namespace nbt
