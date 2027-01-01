// SPDX-License-Identifier: MPL-2.0
/* layer_manager.hpp's show, holds, surfaceBound and restore on the original NBT
 * (nbt/display/wal.hpp). A window of ours is shown only when WalServer's table, read at that
 * moment, shows neither the camera's nor a video's window and leaves a z between them and
 * iDrive's (a lower z is in front): just in front of iDrive, behind every video window. While
 * shown, WalServer notices trigger a new check, including when iDrive retains focus. */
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
const uint64_t kRefreshMs = 15000, kLookMs = 1000;

int opened[kOursCount]; // windows of this process, by surface number (0: none)
int shownSurface = 0;   // shown by this process, until restore()
bool hidden = false;    // yielded to a video until a fresh table allows a return
uint64_t refreshMs = 0; // backstop for lost notices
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
    return platform::unit().screen == platform::kWal;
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
    // The alpha overlay is memory-only on WAL. Never query WalServer for it.
    if (surface == kVolumeSurface) {
        return false;
    }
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

core::Status position(const Table &table, long &z, long &behind) {
    const unsigned videos[] = {kEarlyVideo, kVideo, kVideoRear};
    const Window *hmi = table.find(kHmi);
    const Window *assist = table.find(kAssist);
    if (assist && assist->visible) {
        return core::Status::error(EBUSY, "the parking view is on the screen");
    }
    behind = -1; // the largest z of a video window: ours must be larger (further back)
    for (unsigned i = 0; i < 3; ++i) {
        const Window *video = table.find(videos[i]);
        if (video && video->visible) {
            return core::Status::error(EBUSY, "the camera or a video is on the screen");
        }
        // The early video's, hidden and kept behind iDrive (NBT_M15392A: 300, iDrive at 256), is
        // covered by iDrive as well: no place depends on it. Shown or moved, it is a notice
        // (wal_events). The cameras' own windows always count.
        if (video && videos[i] == kEarlyVideo && hmi && video->z > hmi->z) {
            continue;
        }
        behind = video && video->z > behind ? video->z : behind;
    }
    z = hmi && hmi->z > 0 ? hmi->z - 1 : -1;
    if (z < 0 || z <= behind) {
        nbt_logf("WAL: no z behind the videos (z %ld or more) and in front of iDrive (z %ld)",
                 behind + 1, hmi ? hmi->z : -1L);
        return core::Status::error(EBUSY, "no place behind the camera and in front of iDrive");
    }
    return core::Status();
}

bool covered() {
    return hidden;
}

// The gamepad watcher runs in another process. Its answer comes from the actual
// visible window, never from this process's last show(). A failed read drops focus.
static int otherHolds(unsigned id, uint64_t at) {
    static unsigned owner = 0;
    static uint64_t until = 0;
    if (!id) {
        return 0;
    }
    if (eventsChanged(id) || !at || at >= until) {
        Table table;
        char why[160] = "";
        long z, behind;
        owner = 0;
        until = at + kLookMs;
        if (readTable(table, why, sizeof(why)) && position(table, z, behind).ok() &&
            eventsChanged(id) <= 0) {
            const Window *w = table.find(id);
            if (w && w->visible && w->z > behind && w->z <= z) {
                owner = id;
                until = at + kRefreshMs;
            }
        }
    }
    return owner == id ? 1 : 0;
}

// A held panel is in a separate host process. It may never replace the
// Manager menu or a foreground application, even if a hold is still pending.
static bool panelAvailable(const Table &table) {
    for (unsigned i = 0; i < kOursCount; ++i) {
        const Window *other = table.find(app::kd::wal_id(kOurs[i]));
        if (other && other->visible) {
            return false;
        }
    }
    return table.find(app::kd::wal_id(kPanelPicture)) != NULL;
}

bool makeWay(int surface) {
    if (surface != shownSurface || hidden) {
        return false;
    }
    const unsigned id = app::kd::wal_id(surface);
    const int event = eventsChanged(surface == kPanelPicture ? id : 0);
    if (!event) {
        return false;
    }
    refreshMs = 0; // holds() reads the table: this notice is gone from the log
    if (event < 2) {
        return false;
    }
    char window[16];
    text(id, window, sizeof(window));
    hidden = control(window, "visible", "0") == 0;
    return true;
}

int holds(int surface) {
    const uint64_t at = now();
    const unsigned id = app::kd::wal_id(surface);
    if (!shownSurface) {
        return otherHolds(id, at);
    }
    if (surface != shownSurface) {
        return 0;
    }
    const int event = eventsChanged(surface == kPanelPicture ? id : 0);
    if (!event && at && at < refreshMs) {
        return hidden ? 0 : 1;
    }
    char window[16], order[24], why[160] = "";
    text(id, window, sizeof(window));
    // A video may be coming in front of ours: hide before the slower table query. Other
    // changes (iDrive's z, a video hidden, a window made or closed) only call for the query.
    if (event > 1 && !hidden) {
        if (control(window, "visible", "0")) {
            return 0;
        }
        hidden = true;
    }
    Table table;
    long z, behind;
    refreshMs = at + kLookMs;
    const bool clear = readTable(table, why, sizeof(why)) && position(table, z, behind).ok() &&
                       (surface != kPanelPicture || panelAvailable(table));
    const int during = eventsChanged(0);
    if (!clear || during > 1) {
        if (!hidden && control(window, "visible", "0")) {
            return 0;
        }
        hidden = true;
        return 0;
    }
    if (during > 0) { // changed meanwhile: the table may be behind; asked at the next check
        return hidden ? 0 : 1;
    }
    snprintf(order, sizeof(order), "%ld", z);
    if (control("zorder", window, order) || (hidden && control(window, "visible", "1"))) {
        (void)control(window, "visible", "0");
        hidden = false; // Lost: the caller restores iDrive
        return 0;
    }
    hidden = false;
    refreshMs = at + kRefreshMs;
    return 1;
}

core::Status show(int surface, int *replaced, int overlay) {
    (void)overlay; // no overlay window on this unit
    const unsigned id = app::kd::wal_id(surface);
    (void)eventsChanged(0); // follow changes from before the initial snapshot
    Table table;
    char why[160] = "";
    if (!id || !readTable(table, why, sizeof(why))) {
        nbt_logf("WAL: not shown: %s", id ? why : "no WAL id");
        return core::Status::error(id ? EAGAIN : EBUSY, "the screen's windows could not be read");
    }
    if (surface == kPanelPicture && !panelAvailable(table)) {
        return core::Status::error(EBUSY, "the panel is unavailable");
    }
    logTable(table);
    long z, behind;
    const core::Status place = position(table, z, behind);
    const int during = eventsChanged(0);
    if (during > 1) {
        return core::Status::error(EAGAIN, "the display changed during the window check");
    }
    if (!place.ok()) {
        return place;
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
    hidden = false;
    refreshMs = during > 0 ? 0 : now() + kRefreshMs; // changed meanwhile: checked again soon
    if (control("zorder", idText, zText) != 0 || control(idText, "visible", "1") != 0) {
        (void)restore();
        return core::Status::error(EIO, "WalControl refused");
    }
    nbt_logf("WAL: 0x%x shown at z %ld (iDrive's %ld, videos' at most %ld)", id, z, z + 1, behind);
    if (replaced) {
        *replaced = 256;
    }
    return core::Status();
}

bool restore() {
    // The hold may end because another application just took focus. Only
    // release our own window. Never hide the window taking over from us.
    if (shownSurface == kPanelPicture) {
        char id[16];
        text(app::kd::wal_id(shownSurface), id, sizeof(id));
        if (control(id, "visible", "0")) {
            return false;
        }
        (void)control("zorder", id, id);
        shownSurface = 0;
        hidden = false;
        closeEvents();
        return true;
    }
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
    hidden = false;
    closeEvents();
    return had;
}

} // namespace wal

} // namespace display
} // namespace nbt

#endif // NBT_WAL_DISPLAY
