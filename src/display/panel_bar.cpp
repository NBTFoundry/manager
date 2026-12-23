// SPDX-License-Identifier: MPL-2.0
// The bar surface and iDrive's copy for capability `capture` (bridge 1.22,
// docs/capture-bridge.md).
#include "layer_tool.hpp"
#include "nbt/display/layer_manager.hpp"

#include <stdio.h>

namespace nbt {
namespace display {

using namespace layer_tool;

int panelBar(bool visible, long long *native) {
    const long long now = nativeSurface(kPanelBar);
    if (now <= 0) {
        *native = 0;
        return -1;
    }
    char id[16];
    snprintf(id, sizeof(id), "%d", kPanelBar);
    if (now != *native) {
        int width = 0, height = 0;
        if (!panelSize(width, height)) {
            return -1;
        }
        setSurfaceRegions(id, width, height);
        *native = now;
    }
    return run("set", "surface", id, "visibility", visible ? "1" : "0") ? 1 : 0;
}

bool dumpHmi(const char *path) {
    return run("dump", "surface", NBT_HMI_SURFACE_ID, "to", path) == 0;
}

} // namespace display
} // namespace nbt
