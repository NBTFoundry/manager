// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PROCESS_HOST_BRIDGE_HPP
#define NBT_PROCESS_HOST_BRIDGE_HPP

/* A host's part of bridge 1.6 for one user launch (docs/app-bridge.md):
 *  - `hold`: the request file it creates (the child's fd 9), relayed to the
 *    iDrive plugin once the child is ready, refreshed every second, released
 *    when the child ends;
 *  - `car-data`: the record of the names the application declared, refreshed
 *    every second while it runs, which the plugin subscribes to;
 *  - `net`: the packet-filter rules it declared, opened before the start and
 *    closed at its end, with a record saying so (a wfd0 rule keeps the Wi-Fi
 *    Direct group on);
 *  - `diag` (1.8): the application's socket (the child's fd 10) and the
 *    service answering it (process/diag_service.hpp); a policy that may clear
 *    fault codes or control adds driving.speedActual to the car data it asks
 *    for;
 *  - `companion` (1.9): the page file it creates (the child's fd 11), and
 *    the phone's events, both removed at the start and the end;
 *  - `someip` (1.18): the application's socket (the child's fd 14) and the
 *    service relaying it (process/someip_service.hpp);
 *  - `dsi` (1.19): the application's socket (the child's fd 15) and the
 *    service holding its DSI clients (process/dsi_service.hpp);
 *  - `accessory` (1.19): the application's stream (the child's fd 16) and
 *    the service holding its phones on USB (process/accessory_service.hpp);
 *  - `wifi`, `spp` and `tap` (1.21): the application's sockets (the child's
 *    fds 17, 18 and 19) and their services (process/car_link_services.hpp);
 *  - `capture` (1.22): the application's socket (fd 20) and its service
 *    (process/capture_service.hpp), allowed once the panel is granted.
 *  - `hud` (1.25): the shared display socket (fd 21) and host arbitration. */

#include "nbt/app_settings.h"
#include "nbt/bridge.h"
#include "nbt/bridge_hold.h"
#include "nbt/cds_policy.h"
#include "nbt/fs.h"
#include "nbt/net_policy.h"
#include "nbt/process/accessory_service.hpp"
#include "nbt/process/capture_service.hpp"
#include "nbt/process/car_link_services.hpp"
#include "nbt/process/diag_service.hpp"
#include "nbt/process/dsi_service.hpp"
#include "nbt/process/hud.hpp"
#include "nbt/process/someip_service.hpp"

#include <stdint.h>

namespace nbt {
namespace process {

class HostBridge {
public:
    HostBridge();
    ~HostBridge();
    /* Before the spawn, by grant. What cannot be provided is left out, and its
     * variables taken out of `environment`, as for the status channel. */
    bool prepare(nbt_fs *fs, const char *app, const char *grantCaps,
                 const nbt_bridge_requirement &need, nbt_app_environment *environment);
    int holdFd() const {
        return holdFd_;
    }
    int companionFd() const {
        return companionFd_;
    }
    /* The application's end of the diag socket, or -1. */
    int diagFd() const {
        return diagChild_;
    }
    /* The application's end of the SOME/IP socket, or -1. */
    int someipFd() const {
        return someipChild_;
    }
    /* The application's end of the DSI socket, or -1. */
    int dsiFd() const {
        return dsiChild_;
    }
    /* The application's end of the accessory stream, or -1. */
    int accessoryFd() const {
        return accessoryChild_;
    }
    /* The application's ends of the `wifi`, `spp` and `tap` sockets, or -1. */
    int wifiFd() const {
        return wifiChild_;
    }
    int sppFd() const {
        return sppChild_;
    }
    int tapFd() const {
        return tapChild_;
    }
    /* The application's end of the `capture` socket, or -1. */
    int captureFd() const {
        return captureChild_;
    }
    /* Whether the application got the panel (NBT_PANEL): `capture` acts only then. */
    void allowCapture(bool panel) {
        capture_.allow(panel);
    }
    int hudInput() const {
        return hud_.input();
    }
    int hudFd() const {
        return hud_.child();
    }
    void poll(uint64_t nowMs, bool ready, bool paused = false);
    void stop();
    /* Whether iDrive is held for the application now: its request is `hold` or
     * `peek` and the plugin answered `held` to it (as of the last poll). */
    bool onScreen() const {
        return onScreen_;
    }

private:
    HostBridge(const HostBridge &);
    HostBridge &operator=(const HostBridge &);
    void relay(uint64_t nowMs, nbt_hold_word word);
    bool heldNow() const;
    void prepareDiag(const nbt_bridge_requirement &need, const char *grantCaps,
                     nbt_app_environment *environment);
    void prepareSomeip(const nbt_bridge_requirement &need, const char *grantCaps,
                       nbt_app_environment *environment);
    void prepareDsi(const nbt_bridge_requirement &need, const char *grantCaps,
                    nbt_app_environment *environment);
    bool prepareAccessory(const nbt_bridge_requirement &need, const char *grantCaps,
                          nbt_app_environment *environment);
    void prepareCarLinks(const nbt_bridge_requirement &need, const char *grantCaps,
                         nbt_app_environment *environment);

    nbt_fs *fs_;
    char app_[NBT_HOLD_APP_MAX + 1];
    const char *dir_;
    int holdFd_, diagChild_, companionFd_, someipChild_, dsiChild_, accessoryChild_, wifiChild_,
        sppChild_, tapChild_, captureChild_;
    bool carData_, netOpen_, haveRequest_, relayed_, wantSpeed_, onScreen_;
    char cds_[NBT_CDS_POLICY_MAX + 1];
    DiagService diag_;
    SomeipService someip_;
    DsiService dsi_;
    AccessoryService accessory_;
    WifiService wifi_;
    SppService spp_;
    TapService tap_;
    CaptureService capture_;
    Hud hud_;
    char net_[NBT_NET_POLICY_MAX + 1];
    uint64_t requestSequence_, relayMs_, recordMs_, holdSinceMs_;
    nbt_hold_word requestWord_;
};

} // namespace process
} // namespace nbt

#endif
