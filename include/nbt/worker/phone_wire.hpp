// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_WORKER_PHONE_WIRE_HPP
#define NBT_WORKER_PHONE_WIRE_HPP
#include <stddef.h>
#include <stdint.h>
namespace nbt {
namespace worker {
namespace phonewire {
static const size_t kHeader = 12, kPayload = 4096, kFrame = kHeader + kPayload;
/* The most DATA frames a side may leave unanswered, and the mark of a phone
 * that asks for a window (PhoneChannel). */
static const unsigned kWindow = 16;
static const uint32_t kWindowOffer = 0x57000000u, kWindowOfferMask = 0xff000000u;
enum Kind { Hello = 1, Open = 2, Data = 3, End = 4, Reset = 5, Ack = 6, Heartbeat = 7 };
struct Frame {
    uint8_t kind;
    uint32_t id;
    const uint8_t *data;
    size_t size;
};
/* 0 incomplete, -1 malformed, otherwise complete frame size. */
int decode(const uint8_t *data, size_t size, Frame &out);
/* Room for a window of whole frames in a stream socket: at the default 4 KiB
 * each frame is cut in two, and over USB its first part, a multiple of the
 * packet size, costs a zero-length transfer more. */
void roomy(int fd);
size_t encode(uint8_t *out, uint8_t kind, uint32_t id, const uint8_t *data, size_t size);
} // namespace phonewire
} // namespace worker
} // namespace nbt
#endif
