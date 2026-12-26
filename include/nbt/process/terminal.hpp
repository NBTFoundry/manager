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
    // Keep the frame we will actually send, including the displayed RPM.
    static bool changed(nbt_hud_packet &last, const nbt_hud_packet &p, bool bitmap);
    void vector(const nbt_hud_frame &f, bool f15, bool compact);
    void bitmap(const nbt_hud_packet &p, bool nbt, unsigned shown, const uint8_t *video = nullptr);
};
} // namespace process
} // namespace nbt
