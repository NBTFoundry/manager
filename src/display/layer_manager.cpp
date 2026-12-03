// SPDX-License-Identifier: MPL-2.0
#include "nbt/display/layer_manager.hpp"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace nbt {
namespace display {
namespace {

const char kLayer[] = "0x80000000";

int run(const char *a, const char *b, const char *c, const char *d = NULL, const char *e = NULL,
        const char *f = NULL, const char *g = NULL, const char *h = NULL, const char *i = NULL) {
    const char *const args[] = {a, b, c, d, e, f, g, h, i, NULL};
    char output[256];
    return control(args, output, sizeof(output));
}

// The surfaces after "surface render order:" in `get layer` output, e.g.
// "    - surface render order: 1281(0x501), 1280(0x500),". Returns how many
// (at most `max` are kept), or -1 when the line is missing or malformed.
int layerOrder(const char *dump, long *ids, int max) {
    const char *at = strstr(dump, "surface render order:");
    if (!at) {
        return -1;
    }
    at += strlen("surface render order:");
    int count = 0;
    for (;;) {
        while (*at == ' ' || *at == ',' || *at == '\t') {
            ++at;
        }
        if (!*at || *at == '\n' || *at == '\r') {
            return count;
        }
        if (*at < '0' || *at > '9') {
            return -1;
        }
        char *end = NULL;
        const long id = strtol(at, &end, 10);
        if (count < max) {
            ids[count] = id;
        }
        ++count;
        at = end;
        while (*at && *at != ',' && *at != '\n') {
            ++at;
        }
    }
}

// The render order of layer 0x80000000, or -1 when LayerManager gave none.
int hmiLayer(long *ids, int max) {
    char output[1024];
    const char *const args[] = {"get", "layer", kLayer, NULL};
    return control(args, output, sizeof(output)) < 0 ? -1 : layerOrder(output, ids, max);
}

bool ours(long id) {
    return id == kManagerSurface || id == kAppSurface || id == kVolumeSurface;
}

bool panelAcceptsSwap(const long *ids, int count) {
    if (count == 1 && ids[0] == 256) {
        return true;
    }
    if (count < 1) {
        return false;
    }
    for (int i = 0; i < count; ++i) {
        if (!ours(ids[i])) {
            return false;
        }
    }
    return true;
}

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

void setSurfaceRegions(const char *id, int panelWidth, int panelHeight) {
    char w[16], h[16];
    snprintf(w, sizeof(w), "%d", panelWidth);
    snprintf(h, sizeof(h), "%d", panelHeight);
    run("set", "surface", id, "source", "region", "0", "0", w, h);
    run("set", "surface", id, "destination", "region", "0", "0", w, h);
}

} // namespace

long long nativeSurface(int surface) {
    char id[16], output[1024];
    snprintf(id, sizeof(id), "%d", surface);
    const char *const args[] = {"get", "surface", id, NULL};
    if (control(args, output, sizeof(output)) < 0) {
        return -1;
    }
    // 4294967295 (or nothing) means no window is bound yet.
    const char *native = strstr(output, "native surface:");
    const long long value = native ? strtoll(native + 15, NULL, 10) : -1;
    return value > 0 && value != 4294967295LL ? value : -1;
}

bool surfaceBound(int surface) {
    return nativeSurface(surface) > 0;
}

bool panelSize(int &width, int &height) {
    char output[1024];
    const char *const args[] = {"get", "screen", "0", NULL};
    if (control(args, output, sizeof(output)) < 0) {
        return false;
    }
    // "- resolution:           x=1440, y=540"
    const char *line = strstr(output, "resolution:");
    const char *x = line ? strstr(line, "x=") : NULL;
    const char *y = line ? strstr(line, "y=") : NULL;
    width = x ? atoi(x + 2) : 0;
    height = y ? atoi(y + 2) : 0;
    return width > 0 && width <= 4096 && height > 0 && height <= 4096;
}

int holds(int surface) {
    long ids[8];
    const int count = hmiLayer(ids, 8);
    if (count < 0) {
        return -1;
    }
    for (int i = 0; i < count && i < 8; ++i) {
        if (ids[i] == surface) {
            return 1;
        }
    }
    return 0;
}

core::Status show(int surface, int *replaced, int overlay) {
    // Only iDrive, or our own surfaces, are ever replaced: with Android Auto
    // (or anything else) on the layer, its owner has the panel.
    long ids[8];
    const int count = hmiLayer(ids, 8);
    if (count < 0 || count > 8 || !panelAcceptsSwap(ids, count)) {
        return core::Status::error(EBUSY, count < 0 ? "LayerManager gave no HMI layer order"
                                                    : "another surface has the HMI layer");
    }
    int panelWidth = 0, panelHeight = 0;
    if (!panelSize(panelWidth, panelHeight)) {
        return core::Status::error(ENODEV, "LayerManager screen 0 size unknown");
    }
    char id[16], order[32];
    snprintf(id, sizeof(id), "%d", surface);
    snprintf(order, sizeof(order), "0x%x", static_cast<unsigned>(surface));
    // NBT-AAD's order for its own surface: the picture goes up first.
    run("set", "layer", kLayer, "render", "order", order);
    setSurfaceRegions(id, panelWidth, panelHeight);
    run("set", "surface", "256", "visibility", "0");
    for (int i = 0; i < count; ++i) {
        if (ids[i] != 256 && ids[i] != surface && ids[i] != overlay) {
            char other[16];
            snprintf(other, sizeof(other), "%ld", ids[i]);
            run("set", "surface", other, "visibility", "0");
        }
    }
    run("set", "surface", id, "visibility", "1");
    if (overlay > 0) {
        char ovId[16], ovOrder[32];
        snprintf(ovId, sizeof(ovId), "%d", overlay);
        snprintf(ovOrder, sizeof(ovOrder), "0x%x,0x%x", static_cast<unsigned>(overlay),
                 static_cast<unsigned>(surface));
        setSurfaceRegions(ovId, panelWidth, panelHeight);
        run("set", "surface", ovId, "visibility", "1");
        run("set", "layer", kLayer, "render", "order", ovOrder);
        if (holds(overlay) != 1 || holds(surface) != 1) {
            run("set", "layer", kLayer, "render", "order", order);
        }
    }
    if (holds(surface) != 1) {
        return core::Status::error(EIO, "LayerManager did not take the render order");
    }
    if (replaced) {
        long prev = ids[0];
        if (prev == kVolumeSurface && count > 1) {
            prev = ids[1];
        }
        *replaced = static_cast<int>(prev);
    }
    return core::Status();
}

bool attachOverlay(int overlay, int mainSurface) {
    if (overlay <= 0 || mainSurface <= 0) {
        return false;
    }
    int panelWidth = 0, panelHeight = 0;
    if (!panelSize(panelWidth, panelHeight)) {
        return false;
    }
    char ovId[16], ovOrder[32], plainOrder[16];
    snprintf(ovId, sizeof(ovId), "%d", overlay);
    snprintf(ovOrder, sizeof(ovOrder), "0x%x,0x%x", static_cast<unsigned>(overlay),
             static_cast<unsigned>(mainSurface));
    snprintf(plainOrder, sizeof(plainOrder), "0x%x", static_cast<unsigned>(mainSurface));
    setSurfaceRegions(ovId, panelWidth, panelHeight);
    run("set", "surface", ovId, "visibility", "1");
    run("set", "layer", kLayer, "render", "order", ovOrder);
    if (holds(overlay) == 1 && holds(mainSurface) == 1) {
        return true;
    }
    run("set", "layer", kLayer, "render", "order", plainOrder);
    return false;
}

bool restore() {
    long ids[8];
    const int count = hmiLayer(ids, 8);
    if (count < 0 || count > 8) {
        return false;
    }
    bool mine = count == 0;
    for (int i = 0; i < count; ++i) {
        if (!ours(ids[i]) && ids[i] != 256) {
            return false; // Android Auto, or anything else, keeps the panel
        }
        mine = mine || ours(ids[i]);
    }
    if (!mine) {
        return false;
    }
    run("set", "layer", kLayer, "render", "order", "0x100");
    run("set", "surface", "256", "visibility", "1");
    for (int i = 0; i < count; ++i) {
        if (ours(ids[i])) {
            char id[16];
            snprintf(id, sizeof(id), "%ld", ids[i]);
            run("set", "surface", id, "visibility", "0");
        }
    }
    return true;
}

int renderOrder(long *ids, int max) {
    return hmiLayer(ids, max);
}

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
    long ids[8];
    const int count = hmiLayer(ids, 8);
    if (count < 0 || count > 8) {
        return kWaiting;
    }
    if (view == kHidden) {
        return hide(ids, count);
    }
    for (int i = 0; i < count; ++i) {
        if (ours(ids[i])) {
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
            appendOrder(order, sizeof(order), 256);
        }
        // What appears goes up before the order changes, what leaves after,
        // so no step shows an empty panel.
        if (view == kPeek) {
            run("set", "surface", "256", "visibility", "1");
        }
        if (!pictureVisible_) {
            setVisibility(kPanelPicture, true);
            pictureVisible_ = true;
        }
        run("set", "layer", kLayer, "render", "order", order);
        if (view == kShown) {
            run("set", "surface", "256", "visibility", "0");
        }
        composed_ = true;
        long now[8];
        const int taken = hmiLayer(now, 8);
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
        } else if (ids[i] != 256) {
            onlyPanel = false;
        }
    }
    if (!composed_ && !placed) {
        return kDone; // never composed, nothing left over
    }
    if (onlyPanel) {
        run("set", "surface", "256", "visibility", "1");
        run("set", "layer", kLayer, "render", "order", "0x100");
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
