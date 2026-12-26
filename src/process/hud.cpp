// SPDX-License-Identifier: MPL-2.0
#include "nbt/process/hud.hpp"
#include "nbt/app_host.h"
#include "nbt/gui/car_data_relay.hpp"
#include "nbt/gui/hmi_hold.hpp"
#include "nbt/kombi/picture_end.hpp"
#include "nbt/most_policy.h"
#include "nbt/someip_policy.h"
#include "nbt/storage/byte_lock.hpp"
#include <fcntl.h>
#include <new>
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
            if (ip.rules[i].unit == NBT_SOMEIP_UNIT_KOMBI &&
                (ip.rules[i].service == 0xb006 || ip.rules[i].service == 0xb009)) {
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
        kombi::revokePicture(dir_);
        if (hud) {
            nbt_app_environment_remove(env, "NBT_HUD_FD=21");
        }
        return;
    }
    int pair[2];
    if (!socketpair(AF_UNIX, SOCK_DGRAM, 0, pair)) {
        // Some local datagram sockets default to less than one map. Avoid
        // shrinking a larger system queue and keep typed frames usable on
        // systems where buffer size tuning is unavailable.
        int bytes = 0;
        socklen_t len = sizeof(bytes);
        if (!getsockopt(pair[1], SOL_SOCKET, SO_SNDBUF, &bytes, &len) &&
            bytes < static_cast<int>(sizeof(nbt_hud_packet))) {
            bytes = 4 * sizeof(nbt_hud_packet);
            (void)setsockopt(pair[1], SOL_SOCKET, SO_SNDBUF, &bytes, sizeof(bytes));
        }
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
// The decoder already checked the offset, piece length and geometry.
// Never publish a partial frame or renew the previous frame with a fragment.
bool Hud::append(const nbt_hud_packet &piece) {
    const nbt_hud_frame &f = piece.frame;
    const size_t offset = nbt_hud_number(f);
    if (!offset) {
        if (video_ && nbt_hud_time(f) < nbt_hud_time(video_->header)) {
            return false;
        }
        if (!video_) {
            video_.reset(new (std::nothrow) VideoFrame);
        }
        if (!video_) {
            return false;
        }
        video_->header = f;
    } else if (offset != used_ || !video_ || video_->header.detail != f.detail ||
               nbt_hud_time(video_->header) != nbt_hud_time(f)) {
        used_ = 0;
        return false;
    }
    const size_t bytes = nbt_hud_size(f) - sizeof(f);
    memcpy(video_->pixels + offset, piece.pixels, bytes);
    used_ = offset + bytes;
    if (used_ != nbt_hud_video_bytes(f.detail)) {
        return false;
    }
    used_ = 0;
    return true;
}
void Hud::poll(uint64_t now, bool active) {
    if (!dir_) {
        return;
    }
    const bool due = !last_ || now - last_ >= 200;
    if (!due && !streaming_ && active) {
        return;
    }
    if (due) {
        last_ = now;
    }
    if (raw_) {
        if (due) {
            kombi::revokePicture(dir_);
            written_ = writeFrame(path_, nbt_hud_make(NBT_HUD_YIELD, now)) || written_;
        }
        return;
    }
    if (!active && written_) {
        (void)unlink(path_);
        written_ = false;
    }
    nbt_hud_packet packet, latest;
    size_t bytes = 0;
    const char *data = reinterpret_cast<const char *>(&latest);
    // Keep the 5 Hz poll for legacy clients. Only video clients wake on
    // input. Drain at most one canvas per wake so other channels progress.
    for (unsigned i = 0; i < (streaming_ ? 256u : 16u); i++) {
        char buf[sizeof(packet) + 1];
        const ssize_t n = recv(host_.get(), buf, sizeof(buf), 0);
        if (n < 0) {
            break;
        }
        if (!nbt_hud_decode(buf, static_cast<size_t>(n), now, packet)) {
            continue;
        }
        const nbt_hud_frame &f = packet.frame;
        if (f.kind == NBT_HUD_VIDEO_QUERY) {
            if (!streaming_) {
                int capacity = 64 * sizeof(packet);
                (void)setsockopt(host_.get(), SOL_SOCKET, SO_RCVBUF, &capacity, sizeof(capacity));
                streaming_ = true;
            }
            continue;
        }
        if (!active || f.kind == NBT_HUD_YIELD || f.kind == NBT_HUD_FEATURES) {
            used_ = 0;
            continue;
        }
        if (f.kind == NBT_HUD_VIDEO) {
            if (streaming_ && append(packet)) {
                data = reinterpret_cast<const char *>(video_.get());
                bytes = sizeof(f) + nbt_hud_video_bytes(f.detail);
                break;
            }
        } else {
            used_ = 0;
            bytes = nbt_hud_size(f);
            memcpy(&latest, &packet, bytes);
        }
    }
    if (bytes == sizeof(latest.frame) && latest.frame.kind == NBT_HUD_CLEAR) {
        (void)unlink(path_);
        written_ = false;
    } else if (bytes) {
        written_ = !gui::shmemWriteLine(path_, data, bytes) || written_;
    }
    if (!active) {
        used_ = 0;
    }
    if (due && (active || pid_ > 0)) {
        supervise(now);
    }
    if (due && active) {
        nbt_hud_frame f;
        if (!readFrame(features_, now, f) || f.kind != NBT_HUD_FEATURES) {
            f = nbt_hud_make(NBT_HUD_FEATURES, now);
        } else if (!streaming_) {
            // Existing 1.25 readers reject unknown bits and nonzero numbers.
            f = nbt_hud_make(NBT_HUD_FEATURES, nbt_hud_time(f), 0, f.detail & 31u);
        }
        (void)send(host_.get(), &f, sizeof(f), 0);
    }
}
void Hud::stop() {
    if (written_) {
        (void)unlink(path_);
    }
    written_ = false;
    shutdown();
    streaming_ = false;
    used_ = 0;
    video_.reset();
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
