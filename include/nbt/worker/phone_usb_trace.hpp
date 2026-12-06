// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_WORKER_PHONE_USB_TRACE_HPP
#define NBT_WORKER_PHONE_USB_TRACE_HPP

#include "nbt/log.h"

#include <stddef.h>
#include <stdint.h>

namespace nbt {
namespace worker {

/* The debug log's account of a phone's USB link (phone_usb_pump.cpp): who
 * took it, its first transfer (the frame header only, never a body) and its
 * totals when it ends. */
inline void traceTaken(bool taken) {
    nbt_logf("USB phone link: %s",
             taken ? "its stream goes to the phone channel" : "no phone channel wants it; closed");
}

inline void traceFromPhone(uint64_t &total, size_t resumed, const uint8_t *data, size_t size) {
    if (resumed) {
        return; // the rest of a transfer already counted
    }
    if (!total && size) {
        nbt_logf("USB phone link: first %u bytes from the phone (%02x %02x %02x %02x kind %u)",
                 static_cast<unsigned>(size), data[0], size > 1 ? data[1] : 0,
                 size > 2 ? data[2] : 0, size > 3 ? data[3] : 0, size > 4 ? data[4] : 0);
    }
    total += size;
}

inline void traceClosed(uint64_t ms, uint64_t fromPhone, uint64_t toPhone) {
    nbt_logf("USB phone link closed after %llu ms: %llu bytes from the phone, %llu to it",
             static_cast<unsigned long long>(ms), static_cast<unsigned long long>(fromPhone),
             static_cast<unsigned long long>(toPhone));
}

} // namespace worker
} // namespace nbt

#endif
