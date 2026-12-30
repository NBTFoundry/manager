// SPDX-License-Identifier: MPL-2.0
/* Non-blocking diagnostic ring drain called on the plugin's slow poll timer. */
#ifndef NBT_PLUGIN_CAPTURE_DIAG_HPP
#define NBT_PLUGIN_CAPTURE_DIAG_HPP

#include "nbt/capture/back.h"
#include "nbt/capture/diag.h"
#include "nbt/log.h"

#include <stdio.h>

namespace nbt {
namespace plugin {

struct CaptureDiagLogState {
    uint32_t cursor;
    bool initialized;
    unsigned logFile;        /* nbt_log_file() when the context was last logged */
    uint64_t mediaMs, keyMs; /* the last Bluetooth media update, the last key for iDrive */
    /* Of those keys (NBT_CAPTURE_NATIVE_*; an older shim classes none): the last
     * press of MENU or a mode key, the last key that may have chosen a screen (a
     * number key, the centre stack's source keys), the last number key pressed. */
    uint64_t modeMs, maybeMs, pressMs;
    /* The last of MENU, the mode keys and the number keys. */
    uint64_t choseMs() const {
        return modeMs > pressMs ? modeMs : pressMs;
    }
    bool live; /* the last poll read the shim's ring: its keys are known */
};

inline const char *captureDiagKind(unsigned kind) {
    switch (kind) {
    case NBT_CAPTURE_DIAG_INIT:
        return "shim loaded";
    case NBT_CAPTURE_DIAG_OBSERVE:
        return "forwarded";
    case NBT_CAPTURE_DIAG_SUPPRESS:
        return "held";
    case NBT_CAPTURE_DIAG_ESCAPE:
        return "escape";
    case NBT_CAPTURE_DIAG_EXPIRED:
        return "heartbeat expired";
    case NBT_CAPTURE_DIAG_HOLD_DROPPED:
        return "BACK hold dropped";
    case NBT_CAPTURE_DIAG_ROUTE_HIDDEN:
        return "audio connection hidden";
    case NBT_CAPTURE_DIAG_KEY:
        return "key for iDrive";
    case NBT_CAPTURE_DIAG_BACK:
        return "BACK kept from iDrive";
    case NBT_CAPTURE_DIAG_OPTION:
        return "OPTION kept from iDrive";
    default:
        return "?";
    }
}

/* `user` non-NULL: replayed into a new log file, already logged before. */
inline void captureDiagSink(const nbt_capture_diag_slot *slot, void *user) {
    if (!slot || slot->kind == NBT_CAPTURE_DIAG_BLUETOOTH_MEDIA ||
        slot->kind == NBT_CAPTURE_DIAG_NATIVE_KEY) {
        return;
    }
    if (slot->kind == NBT_CAPTURE_DIAG_UNRESOLVED) {
        nbt_logf("capture shim: real DSIClientDataResponse not found; iDrive's DSI data is lost "
                 "(remove the capture shim)");
        return;
    }
    char held[48] = "";
    if (slot->kind == NBT_CAPTURE_DIAG_ESCAPE || slot->kind == NBT_CAPTURE_DIAG_HOLD_DROPPED) {
        snprintf(held, sizeof(held), " BACK held %s%u.%u s", slot->detail == 255 ? ">=" : "",
                 slot->detail / 10u, slot->detail % 10u);
    } else if (slot->kind == NBT_CAPTURE_DIAG_KEY) {
        static const char *const kWhat[] = {"?", "pressed (another FBlock's envelope)",
                                            "pressed (the controller's envelope)", "released",
                                            "not sent: no envelope in time"};
        snprintf(held, sizeof(held), " slot %u %s", static_cast<unsigned>(slot->flags),
                 kWhat[slot->detail < 5u ? slot->detail : 0u]);
    } else if (slot->fblock == NBT_CAPTURE_FBLOCK_CENTER_STACK && slot->detail &&
               (slot->kind == NBT_CAPTURE_DIAG_OBSERVE ||
                slot->kind == NBT_CAPTURE_DIAG_SUPPRESS)) {
        snprintf(held, sizeof(held), " key %u %s", static_cast<unsigned>(slot->detail >> 4),
                 (slot->detail & 15u) == 2u ? "pressed" : "touched");
    } else if (slot->kind == NBT_CAPTURE_DIAG_BACK || slot->kind == NBT_CAPTURE_DIAG_OPTION) {
        snprintf(held, sizeof(held), " %s",
                 slot->detail == NBT_CAPTURE_BACK_KEPT ? "press held"
                 : slot->flags                         ? "release held"
                                                       : "release let through");
    }
    nbt_logf("capture diag%s kind=%u (%s) fblock=0x%02x fkt=0x%04x inst=0x%02x op=0x%02x "
             "gen=%llu ts=%llu%s",
             user ? " (earlier)" : "", static_cast<unsigned>(slot->kind),
             captureDiagKind(slot->kind), static_cast<unsigned>(slot->fblock),
             static_cast<unsigned>(slot->fkt), static_cast<unsigned>(slot->inst),
             static_cast<unsigned>(slot->op), static_cast<unsigned long long>(slot->generation),
             static_cast<unsigned long long>(slot->timestamp_ms), held);
}

inline void captureDiagEvent(const nbt_capture_diag_slot *slot, void *user) {
    CaptureDiagLogState &state = *static_cast<CaptureDiagLogState *>(user);
    if (slot->kind == NBT_CAPTURE_DIAG_BLUETOOTH_MEDIA) {
        state.mediaMs = slot->timestamp_ms;
    } else if (slot->kind == NBT_CAPTURE_DIAG_NATIVE_KEY) {
        state.keyMs = slot->timestamp_ms;
        if (slot->detail == NBT_CAPTURE_NATIVE_MODE) {
            state.modeMs = slot->timestamp_ms;
        } else if (slot->detail == NBT_CAPTURE_NATIVE_FAVOURITE ||
                   slot->detail == NBT_CAPTURE_NATIVE_SOURCE) {
            state.maybeMs = slot->timestamp_ms;
            if (slot->detail == NBT_CAPTURE_NATIVE_FAVOURITE) {
                state.pressMs = slot->timestamp_ms;
            }
        }
    } else if (nbt_log_enabled()) {
        captureDiagSink(slot, NULL);
    }
}

inline void pollCaptureDiag(CaptureDiagLogState &state) {
    nbt_capture_diag_shm snap;
    if (nbt_capture_diag_read(NBT_CAPTURE_DIAG_PATH, &snap) != 0) {
        state.mediaMs = state.keyMs = state.modeMs = state.maybeMs = state.pressMs = 0;
        state.live = false;
        return;
    }
    state.live = true;
    const unsigned file = nbt_log_file();
    if (!state.initialized || state.logFile != file) {
        nbt_logf("capture shim active pid=%d observer=%u", static_cast<int>(snap.pid),
                 static_cast<unsigned>(snap.observer_mode));
        if (state.initialized && state.cursor <= snap.write_seq) {
            // A new log file (switched off and on, or rotated): what the ring
            // still holds of what was logged before, so this file has it too.
            nbt_capture_diag_shm before = snap;
            before.write_seq = state.cursor;
            uint32_t from = 0;
            nbt_capture_diag_drain(&before, &from, NULL, &captureDiagSink, &state);
        }
        state.initialized = true;
        state.logFile = file;
    }
    uint32_t missed = 0;
    nbt_capture_diag_drain(&snap, &state.cursor, &missed, &captureDiagEvent, &state);
    if (missed > 0) {
        state.mediaMs = 0; // the missing events may have included a key
        nbt_logf("capture diag dropped %u ring records", static_cast<unsigned>(missed));
    }
}

} // namespace plugin
} // namespace nbt
#endif
