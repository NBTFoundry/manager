// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_TOUCH_INPUT_HPP
#define NBT_TOUCH_INPUT_HPP

#include <stddef.h>
#include <stdint.h>

namespace nbt {
namespace touch {
enum { kContacts = 5, kMaxBytes = 12 + 6 * kContacts };
enum Phase { Down = 1, Move = 2, Up = 3, Cancel = 4 };
struct Contact {
    uint8_t id, state;
    uint16_t x, y;
};
struct Frame {
    uint32_t sequence;
    uint16_t width, height;
    uint8_t count;
    Contact contacts[kContacts];
};
// One datagram per sample. An empty frame cancels every contact.
size_t encode(const Frame &frame, uint8_t out[kMaxBytes]);
bool decode(const uint8_t *data, size_t size, Frame &out);

struct Event {
    Phase phase;
    int x, y;
};
// Read the first finger in application pixels. A missing sample, lost focus
// or missing finger cancels a press. A move can never start a new press.
class Pointer {
public:
    typedef void (*Delivery)(void *, const Event &);
    Pointer();
    void poll(int fd, int width, int height, Delivery deliver, void *context);
    void feed(const Frame &frame, int width, int height, Delivery deliver, void *context);

private:
    void cancel(Delivery deliver, void *context);
    uint32_t sequence_;
    int finger_, x_, y_;
};
} // namespace touch
} // namespace nbt
#endif
