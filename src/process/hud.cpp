// SPDX-License-Identifier: MPL-2.0
#include "nbt/process/hud.hpp"
#include "nbt/app_host.h"
#include "nbt/gui/car_data_relay.hpp"
#include "nbt/gui/hmi_hold.hpp"
#include "nbt/most/service.hpp"
#include "nbt/most_policy.h"
#include "nbt/someip_policy.h"
#include "nbt/storage/byte_lock.hpp"
#include <dirent.h>
#include <errno.h>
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
        raw_ = turn_.open(dir, app, service ? "hudsvc" : "hud");
        if (most::MostService *const bus = most::MostService::shared()) {
            bus->setGate(turn());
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
// Only the output host scans. Keep an upper bound even with unrelated files.
// Each app owns one replaceable slot. Within a class, keep its display
// time until the slice ends, then choose its lexical successor with wrap.
// No history of stale updates survives a pause, expiry or producer exit.
void Hud::selectFrame(const char *dir_, uint64_t now, nbt_hud_packet &best, unsigned features,
                      Queue &queue) {
    const nbt_hud_frame yield = nbt_hud_make(NBT_HUD_YIELD, now);
    best.frame = nbt_hud_make(NBT_HUD_CLEAR, now);
    DIR *d = opendir(dir_);
    if (!d) {
        best.frame = yield;
        return;
    }
    unsigned priority = 0;
    char winner[256] = {};
    unsigned preference = 0;
    bool asked = false; // an application waits for the cluster: what is there goes first
    for (unsigned i = 0;; i++) {
        errno = 0;
        const dirent *e = readdir(d);
        if (!e || i >= 2048) {
            if (errno || e) {
                best.frame = yield;
            }
            break;
        }
        const bool ask = gui::appRecordEntry(e->d_name, "hudask");
        if (!ask && !gui::appRecordEntry(e->d_name, "hud") &&
            !gui::appRecordEntry(e->d_name, "hudsvc")) {
            continue;
        }
        char path[256];
        const int n = snprintf(path, sizeof(path), "%s/%s", dir_, e->d_name);
        if (n < 0 || static_cast<size_t>(n) >= sizeof(path)) {
            continue;
        }
        char bytes[sizeof(nbt_hud_packet) + 1];
        const int size = gui::shmemReadLine(path, bytes, sizeof(bytes));
        if (size < static_cast<int>(sizeof(nbt_hud_frame))) {
            continue;
        }
        nbt_hud_frame f;
        memcpy(&f, bytes, sizeof(f));
        if (!nbt_hud_valid(f, now) || nbt_hud_size(f) != static_cast<size_t>(size)) {
            continue;
        }
        if (ask) {
            asked = true;
            continue;
        }
        if (f.kind == NBT_HUD_YIELD) {
            best.frame = yield;
            break;
        }
        const unsigned rank = f.kind == NBT_HUD_DRAW ? 5u : f.kind == NBT_HUD_IMAGE ? 4u : f.kind;
        if (f.kind == NBT_HUD_FEATURES) {
            continue;
        }
        if (!rank || rank > 5 || !(features & (1u << (rank - 1)))) {
            continue;
        }
        const unsigned score = rank == 3 ? 4 : rank == 4 ? 3 : rank == 2 ? 2 : 1;
        const int cmp = strcmp(path, queue.current);
        const unsigned order = cmp == 0 && now < queue.until ? 3u : cmp > 0 ? 2u : 1u;
        if (score > priority ||
            (score == priority &&
             (order > preference || (order == preference && strcmp(path, winner) < 0)))) {
            priority = score;
            preference = order;
            memcpy(&best, bytes, static_cast<size_t>(size));
            memcpy(winner, path, static_cast<size_t>(n) + 1);
        }
    }
    closedir(d);
    if (asked && best.frame.kind != NBT_HUD_YIELD) {
        best.frame = nbt_hud_make(NBT_HUD_CLEAR, now);
        priority = 0;
    }
    if (best.frame.kind == NBT_HUD_YIELD || !priority) {
        queue = Queue();
    } else if (now >= queue.until || priority != queue.priority || strcmp(winner, queue.current)) {
        memcpy(queue.current, winner, sizeof(winner));
        queue.until = now + 4000;
        queue.priority = priority;
    }
}
void Hud::poll(uint64_t now, bool active) {
    if (!dir_ || (last_ && now >= last_ && now - last_ < 200)) {
        return;
    }
    last_ = now;
    if (raw_) {
        turn_.poll(now);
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
    turn_.stop();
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
