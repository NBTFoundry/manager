// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_DISPLAY_WAL_LAYER_HPP
#define NBT_DISPLAY_WAL_LAYER_HPP

/* layer_manager.hpp's calls on the original NBT (nbt/display/wal.hpp), and WalServer's window
 * table as `WalControl info` prints it. Private to src/display. */
#include "nbt/core/status.hpp"
#include "nbt/display/wal.hpp"

#if NBT_WAL_DISPLAY

#include <stddef.h>
#include <stdint.h>

namespace nbt {
namespace display {
namespace wal {

/* The firmware's windows that matter: iDrive's, and the early camera's and the videos'
 * (the reverse and other cameras, TV, DVD), which nothing of ours may ever cover. */
const unsigned kHmi = 0x100, kEarlyVideo = 0x400, kVideo = 0x41c, kVideoRear = 0x41d;
/* libwal's ASSIST (on L15184A and M15392A, hidden at z 0 in every table seen): over iDrive when
 * shown, and no place depends on it while hidden. */
const unsigned kAssist = 0x200;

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
/* The car's system log read directly (wal_slog.cpp; NBT_TEST_WAL_EVENTS in host tests): each
 * read() gives what was logged since the last one, the first the log's history. Trivial: zero
 * is closed. */
struct Slog {
    typedef void (*Sink)(void *context, const char *text); // NULL: a record that is no text
    bool isOpen;
    int fd;
    size_t used; // bytes of an event cut short by the last read (a file in tests)
    uint32_t words[1024];
    bool open();
    void close();
    /* Each text event logged since the last call (at most `reads` reads) to sink: 1 all read,
     * 0 more left, -1 the log could not be read (closed). */
    int read(Sink sink, void *context, unsigned reads);

private:
    void deliver(Sink sink, void *context);
};

/* `WalControl info`: the table it prints, else its lines in the system log (those after its own
 * start line, which carries its pid); false, with why, when it failed or the table is not whole. */
bool readTable(Table &table, char *why, size_t size);
/* The table's windows, one log line. */
void logTable(const Table &table);

/* Where a window of ours may go: z just in front of iDrive's, behind every video window
 * (`behind`: their largest z); EBUSY while one is visible or no such z is free. EAGAIN from
 * show(): the table was not read or changed meanwhile, which says nothing; ask again. */
core::Status position(const Table &table, long &z, long &behind);

/* `WalControl` with up to three arguments; its exit status, or -1. */
int control(const char *a, const char *b = NULL, const char *c = NULL);

/* WalServer's notices since the last call (wal_events.cpp), for the windows that matter (iDrive's,
 * the videos', `watched`): 0 none, 1 a change to check, 2 one that may put a video in front of a
 * window of ours (a video shown, WalServer woken, a record not read whole), -1 the log failed. */
int eventsChanged(unsigned watched);
void closeEvents();
bool covered();
bool surfaceBound(int surface);
int holds(int surface);
/* Between two calls of holds(), often: the notices alone. A video may be coming, maybe behind
 * our window: hidden at once, true, and holds() decides. All else waits for its next call. */
bool makeWay(int surface);
core::Status show(int surface, int *replaced, int overlay);
bool restore();

} // namespace wal
} // namespace display
} // namespace nbt

#endif // NBT_WAL_DISPLAY

#endif
