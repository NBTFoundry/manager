// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PROCESS_SOMEIP_LINK_HPP
#define NBT_PROCESS_SOMEIP_LINK_HPP

/* SomeipService's links (someip_service.cpp runs them, someip_link.cpp opens
 * and relays them). Private to src/process. */

#include "nbt/process/someip_service.hpp"
#include "nbt/util.h"

#include <stddef.h>
#include <stdint.h>

namespace nbt {
namespace process {
namespace someip {

const uint64_t kConnectMs = 3000;
// After the application ended: what it sent is delivered for at most this long.
const uint64_t kFinishMs = 1000;
const size_t kOutMax = 32768;
// Link events and refusals in the debug log, per run.
const unsigned kNotesMax = 40;

inline uint64_t nowMs() {
    uint64_t now = 0;
    return nbt_monotonic_ms(&now) ? 0 : now;
}

} // namespace someip

struct SomeipService::Link {
    int fd; // TCP; -1 unused
    uint8_t unit;
    bool connected;
    uint64_t deadlineMs; // connecting: given up then
    size_t outSize;      // bytes waiting for the unit
    size_t inSize;       // bytes of the unit's message being read
    size_t inWant;       // its whole size, 0 until its first 8 bytes came
    uint8_t out[someip::kOutMax];
    uint8_t in[NBT_SOMEIP_MESSAGE_MAX];
};

} // namespace process
} // namespace nbt

#endif
