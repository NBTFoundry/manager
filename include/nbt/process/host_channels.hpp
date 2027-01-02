// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PROCESS_HOST_CHANNELS_HPP
#define NBT_PROCESS_HOST_CHANNELS_HPP
#include "nbt/bridge.h"
#include "nbt/gamepad/relay.hpp"
#include "nbt/process/mic_relay.hpp"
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
    int mic() const {
        return micChild_.get();
    }
    /* The microphone relay's descriptors, for the host's poll (-1: none). */
    int micAppFd() const {
        return mic_.appFd();
    }
    int micMixerFd() const {
        return mic_.mixerFd();
    }
    int wakeFd() const;
    /* `heldTouch`, `heldController`: an application that holds iDrive for its
     * own surface gets its touch (bridge 1.14) or its controller (1.15) while
     * iDrive is held for it (setHeld). Its microphone (`mic`, 1.16) too; an
     * application with the manager's surface has it while not paused. */
    void spawned(bool surface, bool heldTouch = false, bool heldController = false);
    void setHeld(bool held);
    /* Paused: no MOST messages, controller states or gamepad input reach the
     * application. */
    void pause(bool paused);
    void poll(uint64_t now, short events);
    /* Each turn of the host's loop, with when the application was ready (0: not
     * yet): its page takes the controller's pushes half a second after it opened. */
    void opened(uint64_t now, uint64_t readyMs);
    void stop();
    void releaseChildren();

private:
    /* `number-keys`: the note that leaves the keys to iDrive, while shown. */
    void leaveNumberKeys(bool leave);
    void opens(uint64_t since);

    core::UniqueFd most_, gamepad_, controller_, micChild_;
    TouchChannel touch_;
    MicRelay mic_;
    gamepad::Relay relay_; // the GUI owns the pads; this relays them
    bool mostPolled_;
    bool surface_;
    bool heldController_, controllerHeld_, paused_;
    bool numberKeys_, keysLeft_;
    bool opening_;
    uint64_t openSince_; // 0: with the application's start
};
} // namespace process
} // namespace nbt
#endif
