// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/car_data_relay.hpp"
#include "nbt/gui/hmi_hold.hpp"
#include "nbt/process/hud.hpp"
#include "nbt/util.h"
#include <dirent.h>
#include <errno.h>
#include <new>
#include <stdio.h>
namespace nbt {
namespace process {
// Only load the full frame for the winner. Its slot may have been replaced
// since the scan, so validate its length, timestamp and format again.
bool Hud::readVideo(const char *path, std::unique_ptr<VideoFrame> &video, nbt_hud_frame &frame,
                    uint64_t &now) {
    if (!video) {
        video.reset(new (std::nothrow) VideoFrame);
    }
    if (!video) {
        return false;
    }
    const int n =
        gui::shmemReadLine(path, reinterpret_cast<char *>(video.get()), sizeof(VideoFrame));
    const nbt_hud_frame &f = video->header;
    if (n <= int(sizeof(f)) || nbt_monotonic_ms(&now) || f.kind != NBT_HUD_VIDEO ||
        nbt_hud_number(f) || !nbt_hud_valid(f, now) || nbt_hud_time(f) < nbt_hud_time(frame) ||
        size_t(n) != sizeof(f) + nbt_hud_video_bytes(f.detail)) {
        return false;
    }
    frame = f;
    return true;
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
    for (unsigned i = 0;; i++) {
        errno = 0;
        const dirent *e = readdir(d);
        if (!e || i >= 2048) {
            if (errno || e) {
                best.frame = yield;
            }
            break;
        }
        if (!gui::appRecordEntry(e->d_name, "hud") && !gui::appRecordEntry(e->d_name, "hudsvc")) {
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
        // Video records exceed the scan buffer. Only read the winner in full.
        const bool video = f.kind == NBT_HUD_VIDEO;
        if (!nbt_hud_valid(f, now) || (video ? (size != int(sizeof(bytes)) || nbt_hud_number(f) ||
                                                !(features & NBT_HUD_STREAM))
                                             : nbt_hud_size(f) != static_cast<size_t>(size))) {
            continue;
        }
        if (f.kind == NBT_HUD_YIELD) {
            best.frame = yield;
            break;
        }
        const unsigned rank = f.kind == NBT_HUD_DRAW               ? 5u
                              : (video || f.kind == NBT_HUD_IMAGE) ? 4u
                                                                   : f.kind;
        if (f.kind == NBT_HUD_FEATURES || f.kind == NBT_HUD_VIDEO_QUERY) {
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
            memcpy(&best, bytes, video ? sizeof(f) : static_cast<size_t>(size));
            memcpy(winner, path, static_cast<size_t>(n) + 1);
        }
    }
    closedir(d);
    if (best.frame.kind == NBT_HUD_YIELD || !priority) {
        queue = Queue();
    } else if (now >= queue.until || priority != queue.priority || strcmp(winner, queue.current)) {
        memcpy(queue.current, winner, sizeof(winner));
        queue.until = now + 4000;
        queue.priority = priority;
    }
}
} // namespace process
} // namespace nbt
