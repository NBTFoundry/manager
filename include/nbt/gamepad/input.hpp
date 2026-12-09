// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_GAMEPAD_INPUT_HPP
#define NBT_GAMEPAD_INPUT_HPP
#include "nbt/gamepad_wire.h"
namespace nbt {
namespace gamepad {
/* Portable application-side reader of one pad (`pad`, 0: the first), also
 * used by the manager GUI. Another pad's states are passed over. */
class Input {
public:
    explicit Input(unsigned pad = 0);
    bool feed(const uint8_t *data, size_t size, uint64_t now);
    typedef void (*Delivery)(void *, const nbt_gamepad_wire_state &);
    void poll(int fd, uint64_t now, Delivery deliver = NULL, void *context = NULL);
    void reset();
    const nbt_gamepad_wire_state &state() const {
        return state_;
    }
    /* One datagram, then the 500 ms silence check: poll()'s steps, for Pads. */
    void take(const uint8_t *data, size_t size, uint64_t now, Delivery deliver, void *context);
    void expire(uint64_t now, Delivery deliver, void *context);

private:
    nbt_gamepad_wire_state state_;
    uint64_t received_;
    uint32_t sequence_;
    uint8_t pad_;
    bool armed_, sequenced_;
};
/* Every pad on one descriptor (bridge 1.23), each state to its pad's
 * reader; deliveries carry the pad's number in `pad`. */
class Pads {
public:
    Pads();
    void poll(int fd, uint64_t now, Input::Delivery deliver = NULL, void *context = NULL);
    void reset();
    /* A disconnected state for a number beyond NBT_GAMEPAD_PADS. */
    const nbt_gamepad_wire_state &state(unsigned pad) const;
    /* The pads as one, for menus: any pad's buttons, each stick and trigger
     * as pushed furthest, the family of the first connected pad. */
    nbt_gamepad_wire_state merged() const;

private:
    Input pads_[NBT_GAMEPAD_PADS];
    nbt_gamepad_wire_state none_;
};
struct NavigationEvent {
    uint32_t pressed, released, repeated;
};
class Navigation {
public:
    Navigation();
    NavigationEvent update(const nbt_gamepad_wire_state &state, uint64_t now);
    void reset();

private:
    uint32_t buttons_, direction_;
    uint64_t repeatAt_;
};
} // namespace gamepad
} // namespace nbt
#endif
