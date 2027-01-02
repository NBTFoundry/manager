// SPDX-License-Identifier: MPL-2.0
#include "layer_tool.hpp"
#include "nbt/display/layer_manager.hpp"
#include "wal_layer.hpp"

#include <stdio.h>
#include <string.h>

namespace nbt {
namespace display {

using namespace layer_tool;

namespace {

bool panelSurface(long id) {
    return id == kPanelOverlay || id == kPanelPicture || id == kPanelBar;
}

void setVisibility(int surface, bool visible) {
    char id[16];
    snprintf(id, sizeof(id), "%d", surface);
    run("set", "surface", id, "visibility", visible ? "1" : "0");
}

// Appends ",0x<surface>" (no comma first) to a render order being built.
void appendOrder(char *order, size_t size, long surface) {
    const size_t used = strlen(order);
    snprintf(order + used, size - used, "%s0x%lx", used ? "," : "", surface);
}

} // namespace

PanelComposer::PanelComposer()
    : width_(0), height_(0), picture_(0), pictureVisible_(false), extras_(false),
      overlayRefused_(false), barRefused_(false), composed_(false) {
    bound_[0] = bound_[1] = false;
}

// Whether a window is bound to the overlay (0) or the bar (1), asked until it
// is, for as long as the picture's window stays the same.
bool PanelComposer::known(int index, int surface) {
    if (!bound_[index]) {
        bound_[index] = nativeSurface(surface) > 0;
    }
    return bound_[index];
}

PanelComposer::Result PanelComposer::apply(View view) {
#if NBT_WAL_DISPLAY
    if (walScreen()) {
        // A private KD picture, no overlay. Peek yields to iDrive.
        if (view != kShown) {
            if (composed_ && !wal::restore()) {
                return kWaiting;
            }
            composed_ = false;
            return kDone;
        }
        if (composed_ && wal::holds(kPanelPicture)) {
            return kDone;
        }
        if (composed_ && !wal::restore()) {
            return kWaiting;
        }
        composed_ = wal::show(kPanelPicture, NULL, 0).ok();
        return composed_ ? kDone : kBusy;
    }
#endif
    long ids[8];
    const int count = renderOrder(ids, 8);
    if (count < 0 || count > 8) {
        return kWaiting;
    }
    if (view == kHidden) {
        return hide(ids, count);
    }
    for (int i = 0; i < count; ++i) {
        if (managersSurface(ids[i])) {
            return kBusy; // the manager's window, or an application it shows
        }
    }
    if (!width_ && !panelSize(width_, height_)) {
        width_ = height_ = 0;
        return kWaiting;
    }
    // A new window on the picture (the application made its windows again):
    // its surfaces start over, regions and all.
    const long long picture = nativeSurface(kPanelPicture);
    if (picture <= 0) {
        return kWaiting;
    }
    char id[16];
    if (picture != picture_) {
        picture_ = picture;
        bound_[0] = bound_[1] = pictureVisible_ = extras_ = overlayRefused_ = barRefused_ = false;
        snprintf(id, sizeof(id), "%d", kPanelPicture);
        setSurfaceRegions(id, width_, height_);
    }
    for (int attempt = 0; attempt < 2; ++attempt) {
        const bool overlay = !overlayRefused_ && known(0, kPanelOverlay);
        const bool bar = view == kPeek && !barRefused_ && known(1, kPanelBar);
        if (overlay && !extras_) {
            // Up for good: transparent until the application draws on it.
            snprintf(id, sizeof(id), "%d", kPanelOverlay);
            setSurfaceRegions(id, width_, height_);
            setVisibility(kPanelOverlay, true);
            extras_ = true;
        }
        char order[48] = "";
        if (overlay) {
            appendOrder(order, sizeof(order), kPanelOverlay);
        }
        if (bar) {
            appendOrder(order, sizeof(order), kPanelBar);
        }
        appendOrder(order, sizeof(order), kPanelPicture);
        if (view == kPeek) {
            appendOrder(order, sizeof(order), NBT_HMI_SURFACE);
        }
        // What appears goes up before the order changes, what leaves after,
        // so no step shows an empty panel.
        if (view == kPeek) {
            run("set", "surface", NBT_HMI_SURFACE_ID, "visibility", "1");
        }
        if (!pictureVisible_) {
            setVisibility(kPanelPicture, true);
            pictureVisible_ = true;
        }
        run("set", "layer", kLayer, "render", "order", order);
        if (view == kShown) {
            run("set", "surface", NBT_HMI_SURFACE_ID, "visibility", "0");
        }
        composed_ = true;
        long now[8];
        const int taken = renderOrder(now, 8);
        const bool listed = taken >= 0 && taken <= 8;
        bool hasPicture = false, hasOverlay = false, hasBar = false;
        char check[96] = "";
        for (int i = 0; listed && i < taken; ++i) {
            appendOrder(check, sizeof(check), now[i]);
            hasPicture = hasPicture || now[i] == kPanelPicture;
            hasOverlay = hasOverlay || now[i] == kPanelOverlay;
            hasBar = hasBar || now[i] == kPanelBar;
        }
        if (listed && !strcmp(check, order)) {
            return kDone;
        }
        if (!hasPicture) {
            return kRefused; // nothing placed: asked again later, extras and all
        }
        // The picture placed but not the overlay or the bar: it goes on without
        // them, as a plain order, until its window changes.
        const bool dropOverlay = overlay && !hasOverlay, dropBar = bar && !hasBar;
        overlayRefused_ = overlayRefused_ || dropOverlay;
        barRefused_ = barRefused_ || dropBar;
        if (!dropOverlay && !dropBar) {
            return kRefused;
        }
    }
    return kRefused;
}

PanelComposer::Result PanelComposer::hide(const long *ids, int count) {
    bool placed = false, onlyPanel = true;
    for (int i = 0; i < count; ++i) {
        if (panelSurface(ids[i])) {
            placed = true;
        } else if (ids[i] != NBT_HMI_SURFACE) {
            onlyPanel = false;
        }
    }
    if (!composed_ && !placed) {
        return kDone; // never composed, nothing left over
    }
    if (onlyPanel) {
        run("set", "surface", NBT_HMI_SURFACE_ID, "visibility", "1");
        run("set", "layer", kLayer, "render", "order", NBT_HMI_SURFACE_ORDER);
    } else if (placed) {
        char order[64] = ""; // whatever else is there keeps its place
        for (int i = 0; i < count; ++i) {
            if (!panelSurface(ids[i])) {
                appendOrder(order, sizeof(order), ids[i]);
            }
        }
        run("set", "layer", kLayer, "render", "order", order);
    }
    setVisibility(kPanelPicture, false);
    pictureVisible_ = false;
    composed_ = false;
    return kDone;
}

} // namespace display
} // namespace nbt
