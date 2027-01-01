// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_MOST_SEND_GATE_HPP
#define NBT_MOST_SEND_GATE_HPP

#include "nbt/most_wire.h"

namespace nbt {
namespace most {

/* Asked by MostService about its application's messages. */
class SendGate {
public:
    virtual ~SendGate() {
    }
    /* On the host's loop, before a send: false, not yet; it waits, and every later one too. */
    virtual bool may(const nbt_most_wire_message &message, uint64_t now) = 0;
    /* On the DSI thread: whether the application is to see this message. */
    virtual bool shows(uint8_t fblock, uint16_t src, uint16_t dst) = 0;
};

} // namespace most
} // namespace nbt

#endif
