// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_DISPLAY_LAYER_TOOL_HPP
#define NBT_DISPLAY_LAYER_TOOL_HPP

/* What layer_manager.cpp, panel_composer.cpp and the WAL side (wal_layer.cpp) share.
 * Private to src/display. */

#include "nbt/platform/build.hpp"

#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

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
// control() with another tool: `path` run with `args`, its output kept as control()'s;
// `spawned`, when given, receives its pid.
int runTool(const char *path, const char *const args[], char *output, size_t size,
            pid_t *spawned = NULL);
// A tool's output handed to `sink` as it comes, until the tool closes it (true) or the
// monotonic `deadlineMs` passes (false); the wait hook called meanwhile.
typedef void (*ToolSink)(void *context, const char *chunk, size_t size);
bool readTool(int fd, uint64_t deadlineMs, ToolSink sink, void *context);

} // namespace layer_tool
} // namespace display
} // namespace nbt

#endif
