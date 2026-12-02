// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PROCESS_HOST_CHANNELS_HPP
#define NBT_PROCESS_HOST_CHANNELS_HPP
#include "nbt/bridge.h"
#include "nbt/gamepad/relay.hpp"
#include "nbt/process/touch_channel.hpp"
namespace nbt {
namespace process {
class HostChannels {
public:
    HostChannels();
    ~HostChannels();
    void prepare(const char *root, const char *app, const nbt_bridge_requirement &bridge,
                 const char *served, char available[NBT_BRIDGE_CAPS_MAX + 1]);
    int most() const {
        return most_.get();
    }
    int gamepad() const {
        return gamepad_.get();
    }
    int controller() const {
        return controller_.get();
    }
    int touch() const {
        return touch_.fd();
    }
    int wakeFd() const;
    /* `heldTouch`, `heldController`: an application that holds iDrive for its
     * own surface gets its touch (bridge 1.14) or its controller (1.15) while
     * iDrive is held for it (setHeld). */
    void spawned(bool surface, bool heldTouch = false, bool heldController = false);
    void setHeld(bool held);
    /* Paused: no MOST messages, controller states or gamepad input reach the
     * application. */
    void pause(bool paused);
    void poll(uint64_t now, short events);
    void stop();
    void releaseChildren();

private:
    core::UniqueFd most_, gamepad_, controller_;
    TouchChannel touch_;
    gamepad::Relay relay_; // the GUI owns the pads; this relays them
    bool mostPolled_;
    bool surface_;
    bool heldController_, controllerHeld_;
};
} // namespace process
} // namespace nbt
#endif
