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
    virtual bool tick(const nbt_hud_packet &packet, uint64_t now) = 0;
    // Its picture is on the car, or may be.
    virtual bool drawn() const = 0;
    // Its address on the car's MOST bus, 0 elsewhere.
    virtual unsigned address() const {
        return 0;
    }
    // An application draws on the same terminal: its panel is not iDrive's.
    virtual void applicationDraws(bool) {
    }
    // Nothing is left to take off the car's display.
    virtual bool settled() const {
        return true;
    }
};
std::unique_ptr<Display> mostDisplay(const char *profile);
std::unique_ptr<Display> ipDisplay(const char *dir);
bool guidanceIdle(const char *dir);
void displayText(const nbt_hud_frame &f, char (&line)[100]);
} // namespace process
} // namespace nbt
