// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "nbt/hud_wire.h"
#include <memory>
namespace nbt {
namespace process {
class Display {
public:
    virtual ~Display() {
    }
    virtual unsigned capabilities() const = 0;
    virtual uint8_t target() const {
        return 0;
    }
    virtual bool tick(const nbt_hud_packet &packet, uint64_t now,
                      const uint8_t *video = nullptr) = 0;
    // Nothing is left to take off the car's display.
    virtual bool settled() const {
        return true;
    }
};
std::unique_ptr<Display> mostDisplay(const char *profile);
std::unique_ptr<Display> ipDisplay(const char *dir);
bool guidanceIdle(const char *dir);
void hudPixels(const nbt_hud_packet &packet, uint8_t (&pixels)[NBT_HUD_BYTES]);
void displayText(const nbt_hud_frame &f, char (&line)[100]);
} // namespace process
} // namespace nbt
