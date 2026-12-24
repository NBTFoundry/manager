// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_MOST_GATEWAY_GET_HPP
#define NBT_MOST_GATEWAY_GET_HPP
/* Read-only tyre Gets to the head unit's gateway: the one exception to the
 * ring-only destination rule (docs/most-bridge.md, "Sending"). A read-only Get (op 1, no data) of
 * 05.00 C02 or C09 goes to the address the registry lists for 05.00 outside the ring, never
 * broadcast, at most once per function per second per application. Anything else to the head unit's
 * gateway stays NO_DESTINATION. */
#include "nbt/most_wire.h"

#include <stddef.h>
#include <stdint.h>

namespace nbt {
namespace most {

const uint64_t kGatewayGetMs = 1000;  // per function, per application
const uint64_t kGatewayLogMs = 60000; // one log line per application each minute

/* The gateway address for `message` when it is such a Get, else 0. */
uint16_t gatewayDestination(const nbt_most_wire_message &message,
                            const nbt_most_wire_entry *registry, size_t count);

/* One application's Gets to the gateway: allow() is false while the function
 * was asked less than kGatewayGetMs ago (BUSY). Fixed size, no heap. */
class GatewayGets {
public:
    GatewayGets();
    bool allow(uint16_t fkt, uint64_t nowMs, const char *client);

private:
    uint64_t askedMs_[2];
    bool asked_[2];
    uint64_t loggedMs_;
    bool logged_;
};

} // namespace most
} // namespace nbt

#endif
