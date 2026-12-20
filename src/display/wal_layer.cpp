// SPDX-License-Identifier: MPL-2.0
/* layer_manager.hpp's show, holds, surfaceBound and restore on the original NBT
 * (nbt/display/wal.hpp). A window of ours is shown only when WalServer's table, read at that
 * moment, shows neither the camera's nor a video's window and leaves a z between them and
 * iDrive's (a lower z is in front): just in front of iDrive, behind every video window. While
 * shown, its z is put back every few seconds (iDrive renumbers its own); the camera taking the
 * screen later reaches the manager as iDrive's focus leaving it, which hides it (restore()). */
#include "wal_layer.hpp"

#if NBT_WAL_DISPLAY

#include "nbt/app/video_kd.hpp"
#include "nbt/core/system.hpp"
#include "nbt/display/layer_manager.hpp"
#include "nbt/log.h"
#include "nbt/platform/unit.hpp"

#include <errno.h>
#include <stdio.h>

namespace nbt {
namespace display {

namespace {

const int kOurs[] = {kManagerSurface, kAppSurface, kVolumeSurface};
const unsigned kOursCount = sizeof(kOurs) / sizeof(kOurs[0]);
const uint64_t kZAgainMs = 2000, kLookMs = 1000;

int opened[kOursCount]; // windows of this process, by surface number (0: none)
int shownSurface = 0;   // shown by this process, until restore()
long shownZ = -1;       // the z it was given
uint64_t zAgainMs = 0;  // when its z is put back next
uint64_t lookedMs = 0;  // the last table read for another process's window
unsigned lookedFor = 0, lookedFound = 0;

uint64_t now() {
    const core::Result<uint64_t> ms = core::monotonicMs();
    return ms.get() ? ms.value() : 0;
}

void text(unsigned value, char *out, size_t size) {
    snprintf(out, size, "%u", value);
}

} // namespace

bool walScreen() {
    return !platform::unit().qnxScreen;
}

void walOpened(int surface) {
    for (unsigned i = 0; i < kOursCount; ++i) {
        opened[i] = opened[i] == surface ? 0 : opened[i];
    }
    for (unsigned i = 0; i < kOursCount; ++i) {
        if (!opened[i]) {
            opened[i] = surface;
            return;
        }
    }
}

void walClosed(int surface) {
    for (unsigned i = 0; i < kOursCount; ++i) {
        opened[i] = opened[i] == surface ? 0 : opened[i];
    }
}

namespace wal {

bool surfaceBound(int surface) {
    for (unsigned i = 0; i < kOursCount; ++i) {
        if (opened[i] == surface) {
            return true;
        }
    }
    if (surface == shownSurface) {
        return true; // another process's, seen before it was shown: ended with that process
    }
    // Another process's window (an application's): the table, once a second at most.
    const unsigned id = app::kd::wal_id(surface);
    const uint64_t at = now();
    if (id && (lookedFor != id || at >= lookedMs + kLookMs)) {
        Table table;
        char why[160] = "";
        lookedFor = id;
        lookedMs = at;
        lookedFound = readTable(table, why, sizeof(why)) && table.find(id) ? id : 0;
    }
    return id && lookedFound == id;
}

int holds(int surface) {
    if (!shownSurface) {
        return -1; // this process showed nothing: no answer
    }
    if (surface != shownSurface) {
        return 0;
    }
    const uint64_t at = now();
    if (at >= zAgainMs) { // iDrive renumbers its windows' z: ours again just in front of it
        char id[16], z[24];
        text(app::kd::wal_id(surface), id, sizeof(id));
        snprintf(z, sizeof(z), "%ld", shownZ);
        (void)control("zorder", id, z);
        zAgainMs = at + kZAgainMs;
    }
    return 1;
}

core::Status show(int surface, int *replaced, int overlay) {
    (void)overlay; // no overlay window on this unit
    const unsigned id = app::kd::wal_id(surface);
    Table table;
    char why[160] = "";
    if (!id || !readTable(table, why, sizeof(why))) {
        nbt_logf("WAL: not shown: %s", id ? why : "no WAL id");
        return core::Status::error(EBUSY, "the screen's windows could not be read");
    }
    logTable(table);
    const unsigned videos[] = {kEarlyVideo, kVideo, kVideoRear};
    long behind = -1; // the largest z of a video window: ours must be larger (further back)
    for (unsigned i = 0; i < 3; ++i) {
        const Window *video = table.find(videos[i]);
        if (video && video->visible) {
            return core::Status::error(EBUSY, "the camera or a video is on the screen");
        }
        behind = video && video->z > behind ? video->z : behind;
    }
    const Window *hmi = table.find(kHmi);
    const long z = hmi && hmi->z > 0 ? hmi->z - 1 : -1;
    if (z < 0 || z <= behind) {
        nbt_logf("WAL: no z behind the videos (z %ld or more) and in front of iDrive (z %ld)",
                 behind + 1, hmi ? hmi->z : -1L);
        return core::Status::error(EBUSY, "no place behind the camera and in front of iDrive");
    }
    char idText[16], zText[24];
    text(id, idText, sizeof(idText));
    snprintf(zText, sizeof(zText), "%ld", z);
    if (shownSurface && shownSurface != surface) { // the other one of ours goes
        char other[16];
        text(app::kd::wal_id(shownSurface), other, sizeof(other));
        (void)control(other, "visible", "0");
    }
    shownSurface = surface;
    shownZ = z;
    zAgainMs = now() + kZAgainMs;
    if (control("zorder", idText, zText) != 0 || control(idText, "visible", "1") != 0) {
        (void)restore();
        return core::Status::error(EIO, "WalControl refused");
    }
    nbt_logf("WAL: 0x%x shown at z %ld (iDrive's %ld, videos' at most %ld)", id, z, hmi->z, behind);
    if (replaced) {
        *replaced = 256;
    }
    return core::Status();
}

bool restore() {
    // Every window of ours hidden, whoever showed it (the launcher after a GUI's end too); the z
    // this process changed put back (a window's own: the low 16 bits of its id).
    for (unsigned i = 0; i < kOursCount; ++i) {
        char id[16];
        const unsigned wal = app::kd::wal_id(kOurs[i]);
        text(wal, id, sizeof(id));
        (void)control(id, "visible", "0");
        if (kOurs[i] == shownSurface) {
            char z[16];
            text(wal & 0xffffu, z, sizeof(z));
            (void)control("zorder", id, z);
        }
    }
    const bool had = shownSurface != 0;
    shownSurface = 0;
    shownZ = -1;
    return had;
}

} // namespace wal
} // namespace display
} // namespace nbt

#endif // NBT_WAL_DISPLAY
