// SPDX-License-Identifier: MPL-2.0
#include "nbt/process/hud.hpp"
#include "nbt/app_host.h"
#include "nbt/gui/car_data_relay.hpp"
#include "nbt/gui/hmi_hold.hpp"
#include "nbt/most_policy.h"
#include "nbt/someip_policy.h"
#include "nbt/storage/byte_lock.hpp"
#include <fcntl.h>
#include <stdio.h>
#include <sys/socket.h>
#include <unistd.h>
#ifdef __QNX__
#include <sys/dispatch.h>
#endif
namespace nbt {
namespace process {
namespace {
bool rawWriter(const nbt_bridge_requirement &need, const char *caps) {
    nbt_someip_policy ip;
    if (nbt_bridge_cap_has(caps, "someip") && !nbt_someip_policy_parse(need.someip, &ip)) {
        for (unsigned i = 0; i < ip.count; i++) {
            if (ip.rules[i].unit == NBT_SOMEIP_UNIT_KOMBI && ip.rules[i].service == 0xb006) {
                return true;
            }
        }
    }
    nbt_most_policy bus;
    if (nbt_bridge_cap_has(caps, "most") && !nbt_most_policy_parse(need.most, &bus)) {
        for (unsigned i = 0; i < bus.count; i++) {
            const nbt_most_rule &r = bus.rules[i];
            if (r.kind == NBT_MOST_TX && (r.fblock == 0x82 || r.fblock == NBT_MOST_ANY) &&
                (r.inst == 0 || r.inst == 2 || r.inst == NBT_MOST_ANY)) {
                return true;
            }
        }
    }
    return false;
}
bool readFrame(const char *path, uint64_t now, nbt_hud_frame &f) {
    char buf[sizeof(f) + 1];
    if (gui::shmemReadLine(path, buf, sizeof(buf)) != static_cast<int>(sizeof(f))) {
        return false;
    }
    memcpy(&f, buf, sizeof(f));
    return nbt_hud_valid(f, now);
}
bool writeFrame(const char *path, const nbt_hud_frame &f) {
    return !gui::shmemWriteLine(path, reinterpret_cast<const char *>(&f), sizeof(f));
}
} // namespace
bool Hud::claim() {
#ifdef __QNX__
    claim_ = name_attach(NULL, "nbt-manager.hud", 0);
    return claim_ != NULL;
#else
    char path[280];
    snprintf(path, sizeof(path), "%s/hud.lock", dir_);
    lock_.reset(open(path, O_RDWR | O_CREAT | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC, 0600));
    return lock_.valid() && storage::ByteLock::set(lock_.get(), F_WRLCK, 0);
#endif
}
void Hud::prepare(const char *dir, const char *app, const nbt_bridge_requirement &need,
                  const char *caps, nbt_app_environment *env) {
    const bool hud = nbt_bridge_cap_has(caps, "hud");
    raw_ = rawWriter(need, caps);
    if (!hud && !raw_) {
        return;
    }
    dir_ = dir;
    const bool service = nbt_bridge_cap_has(caps, "service") && !nbt_bridge_cap_has(caps, "show");
    if (gui::appRecordPath(dir, app, service ? "hudsvc" : "hud", path_, sizeof(path_)) ||
        gui::appRecordPath(dir, "display", "features", features_, sizeof(features_))) {
        stop();
        if (hud) {
            nbt_app_environment_remove(env, "NBT_HUD_FD=21");
        }
        return;
    }
    if (raw_) {
        if (hud) {
            nbt_app_environment_remove(env, "NBT_HUD_FD=21");
        }
        return;
    }
    int pair[2];
    if (!socketpair(AF_UNIX, SOCK_DGRAM, 0, pair)) {
        host_.reset(pair[0]);
        child_.reset(pair[1]);
        if (!fcntl(pair[0], F_SETFL, O_NONBLOCK) && !fcntl(pair[1], F_SETFL, O_NONBLOCK) &&
            !fcntl(pair[0], F_SETFD, FD_CLOEXEC) && !fcntl(pair[1], F_SETFD, FD_CLOEXEC)) {
            return;
        }
    }
    stop();
    nbt_app_environment_remove(env, "NBT_HUD_FD=21");
}
void Hud::poll(uint64_t now, bool active) {
    if (!dir_ || (last_ && now >= last_ && now - last_ < 200)) {
        return;
    }
    last_ = now;
    if (raw_) {
        written_ = writeFrame(path_, nbt_hud_make(NBT_HUD_YIELD, now)) || written_;
        return;
    }
    nbt_hud_packet packet;
    bool got = false;
    for (unsigned i = 0; i < 16; i++) {
        char buf[sizeof(packet) + 1];
        const ssize_t n = recv(host_.get(), buf, sizeof(buf), 0);
        if (n < 0) {
            break;
        }
        if (n < 2) {
            continue;
        }
        const unsigned kind = static_cast<unsigned char>(buf[1]);
        if (kind > NBT_HUD_TURN && kind != NBT_HUD_IMAGE && kind != NBT_HUD_DRAW) {
            continue;
        }
        if (nbt_hud_decode(buf, static_cast<size_t>(n), now, packet)) {
            got = true;
        }
    }
    nbt_hud_frame &f = packet.frame;
    if (!active || (got && f.kind == NBT_HUD_CLEAR)) {
        if (written_) {
            (void)unlink(path_);
        }
        written_ = false;
    } else if (got) {
        written_ =
            !gui::shmemWriteLine(path_, reinterpret_cast<const char *>(&packet), nbt_hud_size(f)) ||
            written_;
    }
    if (!active) {
        if (pid_ > 0) {
            supervise(now);
        }
        return;
    }
    nbt_hud_frame features;
    const bool offered = readFrame(features_, now, features) && features.kind == NBT_HUD_FEATURES;
    supervise(now);
    f = offered ? features : nbt_hud_make(NBT_HUD_FEATURES, now);
    (void)send(host_.get(), &packet, nbt_hud_size(f), 0);
}
void Hud::stop() {
    if (written_) {
        (void)unlink(path_);
    }
    written_ = false;
    shutdown();
    host_.reset();
    child_.reset();
    lock_.reset();
#ifdef __QNX__
    if (claim_) {
        (void)name_detach(static_cast<name_attach_t *>(claim_), 0);
    }
#endif
    claim_ = NULL;
    dir_ = NULL;
    last_ = 0;
}
} // namespace process
} // namespace nbt
