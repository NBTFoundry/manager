// SPDX-License-Identifier: MPL-2.0
#include "nbt/process/host_bridge.hpp"

#include "nbt/app_host.h"
#include "nbt/diag_policy.h"
#include "nbt/firewall.h"
#include "nbt/gui/car_data_relay.hpp"
#include "nbt/gui/hmi_hold.hpp"
#include "nbt/log.h"
#include "nbt/platform/unit.hpp"
#include "nbt/process/companion_files.hpp"
#include "nbt/process/wireless_log.hpp"
#include "nbt/util.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

namespace nbt {
namespace process {
namespace {

const char *const kWords[] = {"", "hold", "peek", "release"};

void removeRecord(const char *dir, const char *app, const char *suffix) {
    char path[NBT_PATH_MAX];
    if (dir && !gui::appRecordPath(dir, app, suffix, path, sizeof(path))) {
        (void)unlink(path);
    }
}

} // namespace

HostBridge::HostBridge()
    : fs_(NULL), app_(), dir_(NULL), holdFd_(-1), diagChild_(-1), companionFd_(-1),
      someipChild_(-1), dsiChild_(-1), accessoryChild_(-1), wifiChild_(-1), sppChild_(-1),
      tapChild_(-1), captureChild_(-1), carData_(false), netOpen_(false), haveRequest_(false),
      relayed_(false), wantSpeed_(false), onScreen_(false), cds_(), diag_(), someip_(), dsi_(),
      accessory_(), wifi_(), spp_(), tap_(), capture_(), net_(), requestSequence_(0), relayMs_(0),
      recordMs_(0), holdSinceMs_(0), requestWord_(NBT_HOLD_RELEASE) {
}

HostBridge::~HostBridge() {
    stop();
}

bool HostBridge::prepare(nbt_fs *fs, const char *app, const char *grantCaps,
                         const nbt_bridge_requirement &need, nbt_app_environment *environment) {
    fs_ = fs;
    dir_ = nbt_fs_bridge_dir(fs);
    if (!app || strlen(app) > NBT_HOLD_APP_MAX || !dir_ || !grantCaps) {
        return grantCaps && !nbt_bridge_cap_has(grantCaps, "accessory");
    }
    memcpy(app_, app, strlen(app) + 1);
    if (nbt_bridge_cap_has(grantCaps, "hold")) {
        holdFd_ = nbt_fs_bridge_open(fs, app, "hold", 1);
        if (holdFd_ < 0) {
            nbt_logf("host %s: no hold channel (errno %d); started without", app, errno);
            char path[NBT_PATH_MAX], entry[NBT_PATH_MAX + 16];
            nbt_app_environment_remove(environment, "NBT_HOLD_FD=9");
            if (!gui::appHoldAnswerPath(dir_, app, path, sizeof(path))) {
                snprintf(entry, sizeof(entry), "NBT_HOLD_STATE=%s", path);
                nbt_app_environment_remove(environment, entry);
            }
        }
    }
    if (nbt_bridge_cap_has(grantCaps, "companion")) {
        companionRemove(dir_, app); // a crashed host's
        companionFd_ = nbt_fs_bridge_open(fs, app, "page", 1);
        if (companionFd_ < 0) {
            nbt_logf("host %s: no companion page (errno %d); started without", app, errno);
            char path[NBT_PATH_MAX], entry[NBT_PATH_MAX + 24];
            nbt_app_environment_remove(environment, "NBT_COMPANION_FD=11");
            if (!companionEventsPath(dir_, app, path, sizeof(path))) {
                snprintf(entry, sizeof(entry), "NBT_COMPANION_EVENTS=%s", path);
                nbt_app_environment_remove(environment, entry);
            }
        }
    }
    carData_ = need.cds[0] && nbt_bridge_cap_has(grantCaps, "car-data");
    if (carData_) {
        memcpy(cds_, need.cds, sizeof(cds_));
    }
    hud_.prepare(dir_, app_, need, grantCaps, environment); // before what it holds back
    prepareDiag(need, grantCaps, environment);
    prepareSomeip(need, grantCaps, environment);
    prepareDsi(need, grantCaps, environment);
    if (!prepareAccessory(need, grantCaps, environment)) {
        return false;
    }
    prepareCarLinks(need, grantCaps, environment);
    nbt_net_policy policy;
    if (need.net[0] && nbt_bridge_cap_has(grantCaps, "net") &&
        !nbt_net_policy_parse(need.net, &policy)) {
        (void)nbt_firewall_app_close(app); // a crashed host's rules
        bool opened = true;
        unsigned added = 0;
        for (unsigned i = 0; opened && i < policy.count; ++i) {
            for (unsigned bit = NBT_NET_UAP0; opened && bit <= NBT_NET_WFD0; bit <<= 1) {
                const unsigned port = policy.rules[i].port;
                if (!(policy.rules[i].interfaces & bit) ||
                    (bit == NBT_NET_WFD0 && !platform::unit().phoneGroup)) {
                    if (policy.rules[i].interfaces & bit) {
                        wirelessLog("pf %s:%u skipped (no Wi-Fi Direct)",
                                    nbt_net_interface_name(bit), port);
                    }
                    continue;
                }
                const char *interface =
                    bit == NBT_NET_UAP0 ? platform::accessPoint() : nbt_net_interface_name(bit);
                const int refused = nbt_firewall_app_add(app, interface, policy.rules[i].port);
                const int error = errno;
                wirelessPacketFilter(app, interface, port, refused, error);
                if (refused) {
                    nbt_logf("host %s: packet filter rule TCP %u on %s refused (errno %d)", app,
                             port, interface, error);
                    opened = false;
                } else {
                    ++added;
                }
            }
        }
        if (opened && added > 0) {
            netOpen_ = true;
            memcpy(net_, need.net, sizeof(net_));
            nbt_logf("host %s: packet filter open for %s", app, net_);
        } else {
            (void)nbt_firewall_app_close(app);
            char entry[NBT_NET_POLICY_MAX + 16];
            snprintf(entry, sizeof(entry), "NBT_NET=%s", need.net);
            nbt_app_environment_remove(environment, entry);
        }
    }
    return true;
}

void HostBridge::prepareDiag(const nbt_bridge_requirement &need, const char *grantCaps,
                             nbt_app_environment *environment) {
    nbt_diag_policy policy;
    int pair[2] = {-1, -1};
    if (!need.diag[0] || !nbt_bridge_cap_has(grantCaps, "diag")) {
        return;
    }
    if (nbt_diag_policy_parse(need.diag, &policy) || socketpair(AF_UNIX, SOCK_DGRAM, 0, pair) ||
        !diag_.start(fs_, app_, policy, pair[0], dir_)) {
        nbt_logf("host %s: no diag channel (errno %d); started without", app_, errno);
        if (pair[0] >= 0) {
            close(pair[0]);
            close(pair[1]);
        }
        nbt_app_environment_remove(environment, "NBT_DIAG_FD=10");
        return;
    }
    diagChild_ = pair[1];
    (void)fcntl(diagChild_, F_SETFD, FD_CLOEXEC);
    // A clear or a control waits for the car to stand still: its speed, as car data.
    bool changes = false;
    for (unsigned i = 0; i < policy.count; ++i) {
        changes = changes || (policy.rules[i].classes & NBT_DIAG_CHANGES);
    }
    if (!changes) {
        return;
    }
    nbt_cds_policy declared;
    bool listed = false;
    if (cds_[0] && !nbt_cds_policy_parse(cds_, &declared)) {
        for (unsigned i = 0; i < declared.count; ++i) {
            listed = listed || !strcmp(declared.names[i], "driving.speedActual");
        }
    }
    char names[NBT_CDS_POLICY_MAX + 1];
    const int n = listed    ? snprintf(names, sizeof(names), "%s", cds_)
                  : cds_[0] ? snprintf(names, sizeof(names), "%s,driving.speedActual", cds_)
                            : snprintf(names, sizeof(names), "driving.speedActual");
    // Sixteen names already: no room for the speed, and a clear is refused.
    if (n > 0 && static_cast<size_t>(n) < sizeof(names) && !nbt_cds_policy_parse(names, NULL)) {
        memcpy(cds_, names, sizeof(names));
        wantSpeed_ = true;
    }
}

// The plugin's answer since the application's hold began: `held`. The
// plugin numbers its answers by its own monotonic milliseconds (not by the
// request: plugin/plugin.cpp answerApp), so a `held` from before a release
// is older than holdSinceMs_; a `peek` keeps the hold and its answer.
bool HostBridge::heldNow() const {
    char path[NBT_PATH_MAX], line[64];
    if (!dir_ || gui::appHoldAnswerPath(dir_, app_, path, sizeof(path))) {
        return false;
    }
    const int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return false;
    }
    const ssize_t n = pread(fd, line, sizeof(line), 0);
    close(fd);
    uint64_t sequence = 0;
    nbt_hold_state state = NBT_HOLD_ASIDE;
    return n > 0 && !nbt_hold_state_parse(line, static_cast<size_t>(n), &sequence, &state) &&
           state == NBT_HOLD_HELD && sequence >= holdSinceMs_;
}

void HostBridge::relay(uint64_t now, nbt_hold_word word) {
    char path[NBT_PATH_MAX];
    if (snprintf(path, sizeof(path), "%s/nbt-bridge1-hmi", dir_) >=
            static_cast<int>(sizeof(path)) ||
        gui::appHoldRelayWrite(path, now, requestSequence_, app_, word)) {
        nbt_logf("host %s: cannot relay its hold (errno %d)", app_, errno);
    }
    relayMs_ = now;
}

void HostBridge::poll(uint64_t now, bool ready, bool paused) {
    hud_.poll(now, ready && !paused);
    if (holdFd_ >= 0 && ready) {
        char line[NBT_HOLD_LINE_MAX + 1];
        uint64_t sequence = 0;
        nbt_hold_word word = NBT_HOLD_RELEASE;
        const ssize_t n = pread(holdFd_, line, sizeof(line), 0);
        bool changed = false;
        if (n > 0 && !nbt_hold_request_parse(line, static_cast<size_t>(n), &sequence, &word) &&
            (!haveRequest_ || sequence != requestSequence_ || word != requestWord_)) {
            if (word != NBT_HOLD_RELEASE && (!haveRequest_ || requestWord_ == NBT_HOLD_RELEASE)) {
                holdSinceMs_ = now; /* a hold begins */
            }
            haveRequest_ = changed = true;
            requestSequence_ = sequence;
            requestWord_ = word;
            nbt_logf("host %s: hold request %s", app_, kWords[word]);
        }
        if (haveRequest_ && requestWord_ != NBT_HOLD_RELEASE &&
            (changed || now - relayMs_ >= gui::kCarDataRefreshMs)) {
            relay(now, requestWord_);
            relayed_ = true;
        } else if (haveRequest_ && requestWord_ == NBT_HOLD_RELEASE && changed && relayed_) {
            relay(now, NBT_HOLD_RELEASE);
            relayed_ = false;
        }
    }
    const bool onScreen = relayed_ && requestWord_ != NBT_HOLD_RELEASE && heldNow();
    if (onScreen != onScreen_) {
        nbt_logf("host %s: %s", app_, onScreen ? "on screen, iDrive held" : "off screen");
    }
    onScreen_ = onScreen;
    if ((carData_ || netOpen_ || wantSpeed_) &&
        (!recordMs_ || now - recordMs_ >= gui::kCarDataRefreshMs)) {
        recordMs_ = now;
        if ((carData_ || wantSpeed_) && gui::carDataWantWrite(dir_, app_, now, cds_)) {
            nbt_logf("host %s: cannot publish its car data names (errno %d)", app_, errno);
        }
        if (netOpen_ && gui::netRecordWrite(dir_, app_, now, net_)) {
            nbt_logf("host %s: cannot publish its network rules (errno %d)", app_, errno);
        }
    }
}

void HostBridge::stop() {
    hud_.stop();
    onScreen_ = false;
    if (!app_[0]) {
        return;
    }
    if (relayed_) {
        uint64_t now = 0;
        (void)nbt_monotonic_ms(&now);
        relay(now, NBT_HOLD_RELEASE);
        relayed_ = false;
    }
    if (holdFd_ >= 0) {
        close(holdFd_);
        holdFd_ = -1;
    }
    if (companionFd_ >= 0) {
        close(companionFd_);
        companionFd_ = -1;
        companionRemove(dir_, app_);
    }
    diag_.stop();
    if (diagChild_ >= 0) {
        close(diagChild_);
        diagChild_ = -1;
    }
    someip_.stop(); // what the application sent before it ended still goes out
    if (someipChild_ >= 0) {
        close(someipChild_);
        someipChild_ = -1;
    }
    dsi_.stop(); // so do its last requests
    if (dsiChild_ >= 0) {
        close(dsiChild_);
        dsiChild_ = -1;
    }
    accessory_.stop(); // closes its links, gives iDrive its driver back
    if (accessoryChild_ >= 0) {
        close(accessoryChild_);
        accessoryChild_ = -1;
    }
    wifi_.stop();
    spp_.stop(); // the links it opened are the application's, gone with it
    tap_.stop();
    capture_.stop(); // its bar hidden
    int *const links[] = {&wifiChild_, &sppChild_, &tapChild_, &captureChild_};
    for (unsigned i = 0; i < 4; ++i) {
        if (*links[i] >= 0) {
            close(*links[i]);
            *links[i] = -1;
        }
    }
    if (carData_ || wantSpeed_) {
        removeRecord(dir_, app_, "want");
        carData_ = wantSpeed_ = false;
    }
    if (netOpen_) {
        removeRecord(dir_, app_, "net");
        if (nbt_firewall_app_close(app_) < 0) {
            nbt_logf("host %s: packet filter rules not removed (errno %d)", app_, errno);
        }
        netOpen_ = false;
    }
    app_[0] = 0;
}

} // namespace process
} // namespace nbt
