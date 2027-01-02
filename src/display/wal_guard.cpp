// SPDX-License-Identifier: MPL-2.0
/* The launcher's part of the original NBT's car screen (nbt/display/wal.hpp): our windows off the
 * screen for a GUI that stands still. */
#include "wal_layer.hpp"

#if NBT_WAL_DISPLAY

#include "nbt/app/video_kd.hpp"
#include "nbt/core/system.hpp"
#include "nbt/display/layer_manager.hpp"
#include "nbt/log.h"
#include "nbt/time_limits.h"

#include <stdio.h>

namespace nbt {
namespace display {

namespace {
// A GUI beats once a second; what it may not have seen yet as it last did.
const uint64_t kGuardSlackMs = 250;
} // namespace

void hideWindows() {
    if (!walScreen()) {
        return;
    }
    const int surfaces[] = {kManagerSurface, kAppSurface};
    for (unsigned i = 0; i < 2; ++i) {
        char id[16];
        snprintf(id, sizeof(id), "%u", app::kd::wal_id(surfaces[i]));
        (void)wal::control(id, "visible", "0");
    }
}

bool guardCamera(uint64_t silentMs) {
    static uint64_t seenMs = 0; // the last notice that may put a video on the screen; 0 none
    if (!walScreen()) {
        return false;
    }
    const core::Result<uint64_t> now = core::monotonicMs();
    const uint64_t at = now.get() ? now.value() : 0;
    if (wal::eventsChanged(0) > 1) {
        seenMs = at;
    }
    // A GUI that beat after the notice has dealt with it (it looks each 200 ms).
    if (!seenMs || at < silentMs || seenMs + kGuardSlackMs < at - silentMs) {
        seenMs = 0;
        return false;
    }
    if (silentMs < NBT_CAMERA_SILENCE_MS) {
        return false;
    }
    seenMs = 0;
    nbt_logf("a camera or video as the GUI is silent for %u ms: its window hidden",
             static_cast<unsigned>(silentMs));
    hideWindows();
    return true;
}

} // namespace display
} // namespace nbt
#endif
