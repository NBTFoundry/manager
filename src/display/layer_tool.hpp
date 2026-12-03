// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_DISPLAY_LAYER_TOOL_HPP
#define NBT_DISPLAY_LAYER_TOOL_HPP

/* What layer_manager.cpp and panel_composer.cpp share. Private to
 * src/display. */

#include <stddef.h>

namespace nbt {
namespace display {
namespace layer_tool {

const char kLayer[] = "0x80000000";

// A LayerManager command, its output dropped.
int run(const char *a, const char *b, const char *c, const char *d = NULL, const char *e = NULL,
        const char *f = NULL, const char *g = NULL, const char *h = NULL, const char *i = NULL);
// One of the manager's own surfaces.
bool ours(long id);
void setSurfaceRegions(const char *id, int panelWidth, int panelHeight);

} // namespace layer_tool
} // namespace display
} // namespace nbt

#endif
