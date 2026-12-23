// SPDX-License-Identifier: MPL-2.0
/* The vmostd client's parts (nbt/most/vmost.hpp): the connection in vmost.cpp, the bus's
 * registry and the controllers' reports in vmost_bus.cpp. */
#ifndef NBT_MOST_VMOST_CLIENT_HPP
#define NBT_MOST_VMOST_CLIENT_HPP

#include "nbt/core/mutex.hpp"
#include "nbt/most/vmost.hpp"
#include "nbt/most_wire.h"

namespace nbt {
namespace most {
namespace vmost {

const uint16_t kRegistryKey = 0x0200; // the network master, whose registry lists the devices
const uint16_t kRegistryFunction = 0xa01;
const uint16_t kNotification = 0x001;
const size_t kKeysMax = 32;

struct Message {     // VMost_Msg_t
    uint16_t device; // the sender, or whom it is for
    uint8_t fblock, inst;
    uint16_t function;
    uint32_t op;
    uint16_t length;
    uint8_t *data;
    uint32_t channel; // 0: the control channel
};

typedef int (*ConnectFn)(void (*received)(const Message *, void *), void *user, int ownThread);
typedef int (*ShadowFn)(uint8_t fblock, uint8_t inst);
typedef int (*SendFn)(const Message *);
typedef int (*AddressFn)(uint16_t *address);

struct Client {
    const DsiClient *owner;
    nbt_dsi_handlers handlers;
    ConnectFn connect;
    ShadowFn shadow;
    SendFn send;
    AddressFn address;
    const volatile int *connected;
    // One handler at a time, whichever thread calls it.
    core::Mutex turn;
    // Below: what the threads hand to each other.
    core::Mutex lock;
    bool attached, replyDue, commDue, registryDue, controlsDue;
    uint16_t keys[kKeysMax];
    size_t keyCount;
    uint8_t registry[4 * NBT_MOST_WIRE_REGISTRY_MAX]; // as the bus sends it
    size_t registryBytes;
};

inline void put16(uint8_t *out, unsigned value) {
    out[0] = static_cast<uint8_t>(value);
    out[1] = static_cast<uint8_t>(value >> 8);
}

inline void put32(uint8_t *out, uint32_t value) {
    put16(out, value & 0xffff);
    put16(out + 2, value >> 16);
}

/* Asks the network master for the registry; `attempt` picks the address. */
void askRegistry(Client &client, unsigned attempt);
/* Registers the wanted controllers with vmostd and asks those on the bus for their reports.
 * Again with every registry: a device that came back has forgotten who asked. */
void askReports(Client &client);
/* The registry as DSYSMOSTServer's attribute, into `payload`; its length. */
size_t registryPayload(Client &client, uint8_t *payload, size_t size);

} // namespace vmost
} // namespace most
} // namespace nbt

#endif
