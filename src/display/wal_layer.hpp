// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_DISPLAY_WAL_LAYER_HPP
#define NBT_DISPLAY_WAL_LAYER_HPP

/* layer_manager.hpp's calls on the original NBT (nbt/display/wal.hpp), and WalServer's window
 * table as `WalControl info` writes it to the system log. Private to src/display. */
#include "nbt/core/status.hpp"
#include "nbt/display/wal.hpp"

#if NBT_WAL_DISPLAY

#include <stddef.h>

namespace nbt {
namespace display {
namespace wal {

/* The firmware's windows that matter: iDrive's, and the early camera's and the videos'
 * (the reverse and other cameras, TV, DVD), which nothing of ours may ever cover. */
const unsigned kHmi = 0x100, kEarlyVideo = 0x400, kVideo = 0x41c, kVideoRear = 0x41d;

struct Window {
    unsigned id;
    long z;
    bool visible;
};
struct Table {
    Window windows[48];
    int count;
    const Window *find(unsigned id) const;
};
/* `WalControl info`, then its lines read back from sloginfo (those after its own start line,
 * which carries its pid); false, with why, when either tool failed or it wrote no window. */
bool readTable(Table &table, char *why, size_t size);
/* The table's windows, one log line. */
void logTable(const Table &table);

/* `WalControl` with up to three arguments; its exit status, or -1. */
int control(const char *a, const char *b = NULL, const char *c = NULL);

// 1 for a relevant change, 0 for none, -1 to fall back to a table read.
int eventsChanged(unsigned watched);
void closeEvents();
bool covered();
bool surfaceBound(int surface);
int holds(int surface);
core::Status show(int surface, int *replaced, int overlay);
bool restore();

} // namespace wal
} // namespace display
} // namespace nbt

#endif // NBT_WAL_DISPLAY

#endif
