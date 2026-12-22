// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "nbt/hud_wire.h"
namespace nbt {
namespace process {
struct Command {
    unsigned method, size;
    uint8_t bytes[210];
};
// A transaction fits one terminal image plus its presentation commands.
struct Transaction {
    Command commands[260];
    unsigned count;
    Command &add(unsigned method, unsigned handle, unsigned size);
    void visible(unsigned handle, bool on);
    void vector(const nbt_hud_frame &f, bool f15, bool compact);
    void bitmap(const nbt_hud_packet &p, bool nbt, unsigned shown);
};
} // namespace process
} // namespace nbt
