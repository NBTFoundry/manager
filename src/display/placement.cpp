// SPDX-License-Identifier: MPL-2.0
#include "nbt/display/placement.hpp"

#include "nbt/display/layer_manager.hpp"
#include "nbt/log.h"
#include "wal_layer.hpp"

#include <errno.h>

namespace nbt {
namespace display {
namespace {

const uint64_t kBindMs = 20000u, kRetryMs = 250u, kCheckMs = 1000u;
#if NBT_WAL_DISPLAY
// A camera's window may lie behind ours: its notice is looked for more often than the rest.
const uint64_t kNoticeMs = 200u;
#endif

} // namespace

Placement::Placement()
    : surface_(0), overlay_(0), state_(Off), nextMs_(0), noticeMs_(0), giveUpMs_(0), placedMs_(0),
      unbound_(0) {
}

Placement::~Placement() {
    clear();
}

void Placement::place(int surface, uint64_t nowMs) {
    // From one of ours on the panel to the other, it stays until show() swaps
    // them, so the held (frozen) iDrive screen never shows in between.
    if (state_ != OnPanel) {
        clear();
    }
    surface_ = surface;
    state_ = Waiting;
    nextMs_ = nowMs; // LayerManager makes the surface about a second after the first post
    giveUpMs_ = nowMs + kBindMs;
    placedMs_ = nowMs;
}

Placement::State Placement::service(uint64_t nowMs) {
#if NBT_WAL_DISPLAY
    if (state_ == Covered && nowMs >= nextMs_) {
        state_ = OnPanel; // retry the placement check below, without another show()
    } else if (state_ == OnPanel && walScreen() && nowMs < nextMs_ && nowMs >= noticeMs_) {
        noticeMs_ = nowMs + kNoticeMs;
        if (wal::makeWay(surface_)) {
            nextMs_ = nowMs; // the check below, at once
        }
    }
#endif
    if ((state_ != Waiting && state_ != OnPanel) || nowMs < nextMs_) {
        return state_;
    }
    if (state_ == OnPanel) {
        // Android Auto can take the layer without iDrive's focus moving, and a
        // closed window takes its surface with it: input must stop either way.
        // A crashed application's surface stays in the render order after its
        // window closes (dev71: Doom; the screen stayed black), so the window
        // is checked too: twice in a row, as one failed query must not count.
        // A query LayerManager did not answer (a slow tool) says nothing either way:
        // the surface is never taken as lost for it, and the manager does not close.
        nextMs_ = nowMs + kCheckMs;
        const int window = surfaceWindow(surface_);
        unbound_ = window > 0 ? 0 : (window < 0 ? unbound_ : unbound_ + 1);
        if (holds(surface_) == 0 || unbound_ >= 2) {
#if NBT_WAL_DISPLAY
            if (walScreen() && wal::covered() && unbound_ < 2) {
                state_ = Covered;
                return state_;
            }
#endif
            state_ = Lost;
            nbt_logf("surface %d: %s", surface_,
                     unbound_ >= 2 ? "its window is gone" : "no longer on the panel");
        }
        return state_;
    }
    errno = 0; // set only when LayerManagerControl could not run
    if (!surfaceBound(surface_)) {
        nextMs_ = nowMs + kRetryMs;
        if (nowMs >= giveUpMs_) {
            state_ = Failed;
            nbt_logf("surface %d: LayerManager made none within 20 s (errno %d)", surface_, errno);
        }
        return state_;
    }
    int replaced = 0;
    const core::Status status = show(surface_, &replaced, overlay_);
    if (status.code() == EAGAIN && nowMs < giveUpMs_) {
        nextMs_ = nowMs + kRetryMs; // it says nothing either way: asked again
        return state_;
    }
    if (!status.ok()) {
        state_ = Failed;
        nbt_logf("surface %d: %s", surface_, status.message());
        (void)restore();
        return state_;
    }
    state_ = OnPanel;
    unbound_ = 0;
    nextMs_ = nowMs + kCheckMs;
    if (replaced == NBT_HMI_SURFACE) {
        nbt_logf("surface %d: on the panel in place of iDrive", surface_);
    } else {
        nbt_logf("surface %d: on the panel in place of surface %d", surface_, replaced);
    }
    return state_;
}

void Placement::clear() {
    if (state_ != Off) {
        nbt_logf("surface %d: %s", surface_,
                 restore() ? "iDrive restored" : "iDrive already had the panel");
    }
    surface_ = 0;
    unbound_ = 0;
    state_ = Off;
    nextMs_ = giveUpMs_ = 0;
}

} // namespace display
} // namespace nbt
