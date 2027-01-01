// SPDX-License-Identifier: MPL-2.0
// The sockets of the services a host runs for its application: `someip`
// (bridge 1.18), `dsi` and `accessory` (1.19), `wifi`, `spp` and `tap` (1.21), `capture` (1.22).
#include "nbt/process/host_bridge.hpp"

#include "nbt/app_host.h"
#include "nbt/log.h"

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <unistd.h>

namespace nbt {
namespace process {
namespace {

/* A datagram pair with room for several whole messages each way (8 KiB each
 * at most). */
bool datagramPair(int pair[2]) {
    if (socketpair(AF_UNIX, SOCK_DGRAM, 0, pair)) {
        pair[0] = pair[1] = -1;
        return false;
    }
    const int room = 65536;
    for (unsigned i = 0; i < 2; ++i) {
        (void)setsockopt(pair[i], SOL_SOCKET, SO_SNDBUF, &room, sizeof(room));
        (void)setsockopt(pair[i], SOL_SOCKET, SO_RCVBUF, &room, sizeof(room));
    }
    return true;
}

void closePair(int pair[2]) {
    for (unsigned i = 0; i < 2; ++i) {
        if (pair[i] >= 0) {
            close(pair[i]);
            pair[i] = -1;
        }
    }
}

} // namespace

void HostBridge::prepareSomeip(const nbt_bridge_requirement &need, const char *grantCaps,
                               nbt_app_environment *environment) {
    nbt_someip_policy policy;
    int pair[2] = {-1, -1};
    if (!need.someip[0] || !nbt_bridge_cap_has(grantCaps, "someip")) {
        return;
    }
    if (nbt_someip_policy_parse(need.someip, &policy) || !datagramPair(pair) ||
        !someip_.start(app_, policy, pair[0], hud_.turn())) {
        nbt_logf("host %s: no someip channel (errno %d); started without", app_, errno);
        closePair(pair);
        nbt_app_environment_remove(environment, "NBT_SOMEIP_FD=14");
        return;
    }
    someipChild_ = pair[1];
    (void)fcntl(someipChild_, F_SETFD, FD_CLOEXEC);
}

void HostBridge::prepareDsi(const nbt_bridge_requirement &need, const char *grantCaps,
                            nbt_app_environment *environment) {
    nbt_dsi_policy policy;
    int pair[2] = {-1, -1};
    const char *library = NULL;
#ifdef NBT_TESTING
    library = getenv("NBT_TEST_DSI_SERVICES_LIBRARY");
#endif
    if (!need.dsi[0] || !nbt_bridge_cap_has(grantCaps, "dsi")) {
        return;
    }
    if (nbt_dsi_policy_parse(need.dsi, &policy) || !datagramPair(pair) ||
        !dsi_.start(app_, policy, pair[0], library)) {
        nbt_logf("host %s: no dsi channel (errno %d); started without", app_, errno);
        closePair(pair);
        nbt_app_environment_remove(environment, "NBT_DSI_FD=15");
        return;
    }
    dsiChild_ = pair[1];
    (void)fcntl(dsiChild_, F_SETFD, FD_CLOEXEC);
}

bool HostBridge::prepareAccessory(const nbt_bridge_requirement &need, const char *grantCaps,
                                  nbt_app_environment *environment) {
    int pair[2] = {-1, -1};
    if (!nbt_bridge_cap_has(grantCaps, "accessory")) {
        return true;
    }
    // A stream: the phone's reads wait while the application is behind.
    bool ok = !socketpair(AF_UNIX, SOCK_STREAM, 0, pair);
    const int room = 262144;
    for (unsigned i = 0; ok && i < 2; ++i) {
        (void)setsockopt(pair[i], SOL_SOCKET, SO_SNDBUF, &room, sizeof(room));
        (void)setsockopt(pair[i], SOL_SOCKET, SO_RCVBUF, &room, sizeof(room));
    }
    // Only an application that requires USB is refused: one that merely can
    // use it (Android Auto, wireless too) starts without, and takes USB only
    // when it asks for it (its first HELLO).
    const bool required = nbt_bridge_cap_has(need.uses, "accessory");
    if (!ok || !accessory_.start(app_, pair[0], required)) {
        nbt_logf("host %s: no accessory channel (errno %d); %s", app_, errno,
                 required ? "start refused" : "started without");
        closePair(pair);
        nbt_app_environment_remove(environment, "NBT_ACCESSORY_FD=16");
        return !required;
    }
    accessoryChild_ = pair[1];
    (void)fcntl(accessoryChild_, F_SETFD, FD_CLOEXEC);
    return true;
}

void HostBridge::prepareCarLinks(const nbt_bridge_requirement &need, const char *grantCaps,
                                 nbt_app_environment *environment) {
    static const char *const kNames[] = {"wifi", "spp", "tap", "capture"};
    static const char *const kVars[] = {"NBT_WIFI_FD=17", "NBT_SPP_FD=18", "NBT_TAP_FD=19",
                                        "NBT_CAPTURE_FD=20"};
    int *const children[] = {&wifiChild_, &sppChild_, &tapChild_, &captureChild_};
    for (unsigned i = 0; i < 4; ++i) {
        if (!nbt_bridge_cap_has(grantCaps, kNames[i])) {
            continue;
        }
        nbt_tap_policy tap;
        int pair[2] = {-1, -1};
        bool ok = (i != 2 || !nbt_tap_policy_parse(need.tap, &tap)) && datagramPair(pair);
        if (ok) {
            // The service takes the host's end, and closes it if it cannot start.
            const int mine = pair[0];
            pair[0] = -1;
            ok = i == 0   ? wifi_.start(app_, mine)
                 : i == 1 ? spp_.start(app_, mine)
                 : i == 2 ? tap_.start(app_, tap, mine)
                          : capture_.start(app_, mine);
        }
        if (!ok) {
            nbt_logf("host %s: no %s channel (errno %d); started without", app_, kNames[i], errno);
            closePair(pair);
            nbt_app_environment_remove(environment, kVars[i]);
            continue;
        }
        *children[i] = pair[1];
        (void)fcntl(pair[1], F_SETFD, FD_CLOEXEC);
    }
}

} // namespace process
} // namespace nbt
