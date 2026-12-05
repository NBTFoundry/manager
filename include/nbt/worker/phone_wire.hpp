// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_WORKER_PHONE_WIRE_HPP
#define NBT_WORKER_PHONE_WIRE_HPP
#include <stddef.h>
#include <stdint.h>
namespace nbt {
namespace worker {
namespace phonewire {
static const size_t kHeader = 12, kPayload = 4096, kFrame = kHeader + kPayload;
enum Kind { Hello = 1, Open = 2, Data = 3, End = 4, Reset = 5, Ack = 6, Heartbeat = 7 };
struct Frame {
    uint8_t kind;
    uint32_t id;
    const uint8_t *data;
    size_t size;
};
/* 0 incomplete, -1 malformed, otherwise complete frame size. */
int decode(const uint8_t *data, size_t size, Frame &out);
size_t encode(uint8_t *out, uint8_t kind, uint32_t id, const uint8_t *data, size_t size);
} // namespace phonewire
} // namespace worker
} // namespace nbt
#endif
