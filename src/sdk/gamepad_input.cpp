// SPDX-License-Identifier: MPL-2.0
#include "nbt/gamepad/input.hpp"
#include <errno.h>
#include <string.h>
#include <sys/socket.h>
namespace nbt {
namespace gamepad {
Input::Input(unsigned pad)
    : state_(), received_(0), sequence_(0),
      pad_(static_cast<uint8_t>(pad < NBT_GAMEPAD_PADS ? pad : 0)), armed_(false),
      sequenced_(false) {
    state_.pad = pad_;
}
void Input::reset() {
    memset(&state_, 0, sizeof(state_));
    state_.pad = pad_;
    received_ = 0;
    armed_ = sequenced_ = false;
}
bool Input::feed(const uint8_t *data, size_t size, uint64_t now) {
    nbt_gamepad_wire_state next;
    if (nbt_gamepad_wire_decode(data, size, &next)) {
        reset();
        return false;
    }
    if (next.pad != pad_) { // another pad's
        return false;
    }
    const uint32_t delta = next.sequence - sequence_;
    if (sequenced_ && (!delta || delta >= 0x80000000u)) {
        return false;
    }
    sequenced_ = true;
    sequence_ = next.sequence;
    received_ = now;
    if (!next.connected) {
        armed_ = false;
    }
    const bool neutral = !next.buttons && !nbt_gamepad_axis(next.lx, 6553) &&
                         !nbt_gamepad_axis(next.ly, 6553) && !nbt_gamepad_axis(next.rx, 6553) &&
                         !nbt_gamepad_axis(next.ry, 6553) && next.lt < 13107 && next.rt < 13107;
    if (next.connected && neutral) {
        armed_ = true;
    }
    state_ = next;
    if (!armed_) { // controls count once seen neutral; which pad it is, at once
        const uint8_t connected = state_.connected, family = state_.family;
        memset(&state_, 0, sizeof(state_));
        state_.connected = connected;
        state_.family = family;
        state_.pad = pad_;
    }
    return true;
}
void Input::poll(int fd, uint64_t now, Delivery deliver, void *context) {
    if (fd < 0) {
        reset();
        return;
    }
    uint8_t bytes[NBT_GAMEPAD_WIRE_SIZE + 1];
    for (unsigned i = 0; i < 64; ++i) {
        const ssize_t n = recv(fd, bytes, sizeof(bytes), MSG_DONTWAIT);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            if (errno != EAGAIN && errno != EWOULDBLOCK) {
                reset();
            }
            break;
        }
        take(bytes, static_cast<size_t>(n), now, deliver, context);
    }
    expire(now, deliver, context);
}
void Input::take(const uint8_t *data, size_t size, uint64_t now, Delivery deliver, void *context) {
    const bool wasConnected = state_.connected != 0;
    const bool accepted = feed(data, size, now);
    if (deliver && (accepted || (wasConnected && !state_.connected))) {
        deliver(context, state_);
    }
}
void Input::expire(uint64_t now, Delivery deliver, void *context) {
    if (now < received_ || now - received_ > 500) {
        const bool wasConnected = state_.connected != 0;
        reset();
        if (deliver && wasConnected) {
            deliver(context, state_);
        }
    }
}
Pads::Pads() : none_() {
    for (unsigned i = 0; i < NBT_GAMEPAD_PADS; ++i) {
        pads_[i] = Input(i);
    }
}
void Pads::reset() {
    for (unsigned i = 0; i < NBT_GAMEPAD_PADS; ++i) {
        pads_[i].reset();
    }
}
const nbt_gamepad_wire_state &Pads::state(unsigned pad) const {
    return pad < NBT_GAMEPAD_PADS ? pads_[pad].state() : none_;
}
void Pads::poll(int fd, uint64_t now, Input::Delivery deliver, void *context) {
    if (fd < 0) {
        reset();
        return;
    }
    uint8_t bytes[NBT_GAMEPAD_WIRE_SIZE + 1];
    for (unsigned i = 0; i < 64 * NBT_GAMEPAD_PADS; ++i) {
        const ssize_t n = recv(fd, bytes, sizeof(bytes), MSG_DONTWAIT);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            if (errno != EAGAIN && errno != EWOULDBLOCK) {
                reset();
            }
            break;
        }
        // Each reader takes its own pad's; a malformed datagram resets them all.
        for (unsigned p = 0; p < NBT_GAMEPAD_PADS; ++p) {
            pads_[p].take(bytes, static_cast<size_t>(n), now, deliver, context);
        }
    }
    for (unsigned p = 0; p < NBT_GAMEPAD_PADS; ++p) {
        pads_[p].expire(now, deliver, context);
    }
}
namespace {
int16_t further(int16_t a, int16_t b) {
    return (b < 0 ? -static_cast<int>(b) : b) > (a < 0 ? -static_cast<int>(a) : a) ? b : a;
}
} // namespace
nbt_gamepad_wire_state Pads::merged() const {
    nbt_gamepad_wire_state m;
    memset(&m, 0, sizeof(m));
    for (unsigned p = 0; p < NBT_GAMEPAD_PADS; ++p) {
        const nbt_gamepad_wire_state &s = pads_[p].state();
        if (!s.connected) {
            continue;
        }
        if (!m.connected) {
            m.connected = 1;
            m.family = s.family;
        }
        m.buttons |= s.buttons;
        m.lx = further(m.lx, s.lx);
        m.ly = further(m.ly, s.ly);
        m.rx = further(m.rx, s.rx);
        m.ry = further(m.ry, s.ry);
        m.lt = s.lt > m.lt ? s.lt : m.lt;
        m.rt = s.rt > m.rt ? s.rt : m.rt;
    }
    return m;
}
Navigation::Navigation() : buttons_(0), direction_(0), repeatAt_(0) {
}
void Navigation::reset() {
    buttons_ = direction_ = 0;
    repeatAt_ = 0;
}
NavigationEvent Navigation::update(const nbt_gamepad_wire_state &s, uint64_t now) {
    uint32_t buttons = s.connected ? s.buttons : 0;
    if (s.connected) {
        if (s.lx < -6553) {
            buttons |= NBT_GAMEPAD_LEFT;
        }
        if (s.lx > 6553) {
            buttons |= NBT_GAMEPAD_RIGHT;
        }
        if (s.ly < -6553) {
            buttons |= NBT_GAMEPAD_DOWN;
        }
        if (s.ly > 6553) {
            buttons |= NBT_GAMEPAD_UP;
        }
    }
    NavigationEvent e = {buttons & ~buttons_, buttons_ & ~buttons, 0};
    const uint32_t dirs =
        buttons & (NBT_GAMEPAD_UP | NBT_GAMEPAD_DOWN | NBT_GAMEPAD_LEFT | NBT_GAMEPAD_RIGHT);
    if (dirs != direction_) {
        direction_ = dirs;
        repeatAt_ = now + 400;
    } else if (dirs && now >= repeatAt_) {
        e.repeated = dirs;
        repeatAt_ = now + 100;
    }
    buttons_ = buttons;
    return e;
}
} // namespace gamepad
} // namespace nbt
