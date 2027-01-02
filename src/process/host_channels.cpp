// SPDX-License-Identifier: MPL-2.0
#include "nbt/process/host_channels.hpp"
#include "nbt/capture/number_keys.h"
#include "nbt/capture/protocol.h"
#include "nbt/gamepad/service.hpp"
#include "nbt/log.h"
#include "nbt/most_service.h"
#include "nbt/process/host_control.hpp"
#include "nbt/util.h"
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
namespace nbt {
namespace process {
namespace {
const uint64_t kOpenMs = 500;
uint64_t monotonicNow() {
    uint64_t now = 0;
    return nbt_monotonic_ms(&now) ? 0 : now;
}
const char *numberKeysPath() {
#ifdef NBT_TESTING
    const char *path = getenv("NBT_TEST_NUMBER_KEYS");
    if (path && *path) {
        return path;
    }
#endif
    return NBT_CAPTURE_NUMBER_KEYS_PATH;
}
} // namespace
HostChannels::HostChannels()
    : most_(), gamepad_(), controller_(), relay_(), mostPolled_(false), surface_(false),
      heldController_(false), controllerHeld_(false), paused_(false), numberKeys_(false),
      keysLeft_(false), opening_(false), openSince_(0) {
}
HostChannels::~HostChannels() {
    stop();
}
void HostChannels::prepare(const char *root, const char *app, const nbt_bridge_requirement &bridge,
                           const char *served, char available[NBT_BRIDGE_CAPS_MAX + 1]) {
    numberKeys_ = nbt_bridge_cap_has(served, "number-keys") &&
                  (nbt_bridge_cap_has(bridge.uses, "number-keys") ||
                   nbt_bridge_cap_has(bridge.optional, "number-keys"));
    int controller = -1;
    most_.reset(HostControl::prepareMostChannel(app, bridge, served, available, &controller));
    controller_.reset(controller);
    if (nbt_bridge_cap_has(served, "touch") &&
        (nbt_bridge_cap_has(bridge.uses, "touch") ||
         nbt_bridge_cap_has(bridge.optional, "touch")) &&
        !touch_.open(root, app)) {
        char filtered[NBT_BRIDGE_CAPS_MAX + 1];
        nbt_bridge_caps_without(available, "touch", filtered);
        memcpy(available, filtered, sizeof(filtered));
        nbt_logf("host %s: touch channel unavailable", app);
    }
    int micChild = -1;
    if (nbt_bridge_cap_has(served, "mic") &&
        (nbt_bridge_cap_has(bridge.uses, "mic") || nbt_bridge_cap_has(bridge.optional, "mic"))) {
        if (mic_.open(app, &micChild)) {
            micChild_.reset(micChild);
        } else {
            char filtered[NBT_BRIDGE_CAPS_MAX + 1];
            nbt_bridge_caps_without(available, "mic", filtered);
            memcpy(available, filtered, sizeof(filtered));
            nbt_logf("host %s: microphone channel unavailable", app);
        }
    }
    if (!nbt_bridge_cap_has(bridge.uses, "gamepad") &&
        !nbt_bridge_cap_has(bridge.optional, "gamepad")) {
        return;
    }
    int host = -1, child = -1;
    const char *shared = NBT_GAMEPAD_STATE_PATH;
#ifdef NBT_TESTING
    if (getenv("NBT_TEST_GAMEPAD_STATE")) {
        shared = getenv("NBT_TEST_GAMEPAD_STATE");
    }
#endif
    // The pad's family is part of bridge 1.5, the second pad of 1.23; older
    // readers reject them.
    const bool family = bridge.major > 1 || (bridge.major == 1 && bridge.minor >= 5);
    const bool pads = bridge.major > 1 || (bridge.major == 1 && bridge.minor >= 23);
    if (nbt_bridge_cap_has(served, "gamepad") && gamepad::Service::socket(host, child)) {
        gamepad_.reset(child);
        if (relay_.start(host, shared, family, pads ? NBT_GAMEPAD_PADS : 1)) {
            return;
        }
        gamepad_.reset();
    }
    char filtered[NBT_BRIDGE_CAPS_MAX + 1];
    nbt_bridge_caps_without(available, "gamepad", filtered);
    memcpy(available, filtered, sizeof(filtered));
    nbt_logf("host %s: gamepad service unavailable", app);
}
int HostChannels::wakeFd() const {
    return mostPolled_ ? nbt_most_service_fd() : -1;
}
void HostChannels::spawned(bool surface, bool heldTouch, bool heldController) {
    mostPolled_ = most_.valid();
    surface_ = surface;
    heldController_ = !surface && heldController;
    controllerHeld_ = false;
    paused_ = false;
    mic_.setShown(surface);               // a held application's when iDrive is held for it
    touch_.spawned(surface || heldTouch); // the channel stays for whoever forwards
    relay_.setActive(surface);
    opens(0);
    nbt_most_service_controller_shown(surface ? 1 : 0);
    leaveNumberKeys(surface);
    releaseChildren();
}
void HostChannels::setHeld(bool held) {
    if (!surface_) {
        mic_.setShown(held);
    }
    if (heldController_ && held != controllerHeld_) {
        controllerHeld_ = held;
        if (held) {
            opens(monotonicNow());
        }
        nbt_most_service_controller_shown(held ? 1 : 0);
    }
}
// A second push on the entry, made while the application still opens, waited in its socket and
// pressed a button of its page.
void HostChannels::opens(uint64_t since) {
    opening_ = true;
    openSince_ = since;
    nbt_most_service_controller_opening(1);
}
void HostChannels::opened(uint64_t now, uint64_t readyMs) {
    const uint64_t since = openSince_ > readyMs ? openSince_ : readyMs;
    if (opening_ && !paused_ && readyMs && now >= since && now - since >= kOpenMs) {
        opening_ = false;
        nbt_most_service_controller_opening(0);
    }
}
void HostChannels::pause(bool paused) {
    if (!paused) {
        opens(monotonicNow());
    }
    nbt_most_service_pause(paused ? 1 : 0);
    relay_.setActive(!paused && surface_);
    paused_ = paused;
    leaveNumberKeys(!paused && surface_);
    if (surface_) {
        mic_.setShown(!paused);
    }
}
void HostChannels::leaveNumberKeys(bool leave) {
    if (!numberKeys_ || leave == keysLeft_) {
        return;
    }
    const int32_t pid = static_cast<int32_t>(getpid());
    if (!leave) {
        nbt_number_keys_remove(numberKeysPath(), pid);
    } else if (nbt_number_keys_write(numberKeysPath(), pid)) {
        nbt_logf("host: number keys not left to iDrive");
        return;
    }
    keysLeft_ = leave;
}
void HostChannels::releaseChildren() {
    most_.reset();
    gamepad_.reset();
    controller_.reset();
    micChild_.reset();
}
void HostChannels::poll(uint64_t now, short events) {
    if (mostPolled_ && ((events & (POLLERR | POLLHUP | POLLNVAL)) || nbt_most_service_poll(now))) {
        mostPolled_ = false;
        nbt_logf("host: MOST socket closed by the application");
    }
    mic_.poll(now);
}
void HostChannels::stop() {
    leaveNumberKeys(false);
    touch_.close();
    mic_.close();
    relay_.stop();
    releaseChildren();
    nbt_most_service_stop();
    mostPolled_ = false;
}
} // namespace process
} // namespace nbt
