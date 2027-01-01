// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_DISPLAY_LAYER_TOOL_HPP
#define NBT_DISPLAY_LAYER_TOOL_HPP

/* What layer_manager.cpp, panel_composer.cpp and the WAL side (wal_layer.cpp) share.
 * Private to src/display. */

#include "nbt/core/unique_fd.hpp"
#include "nbt/platform/build.hpp"

#include <memory>
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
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
// runTool(): the tool answered (it closed its output) and had not ended a second later. Its
// answer is its output; its status is not known, and is no success to those who ask for it.
const int kNoStatus = 256;
// control() with another tool: `path` run with `args`, its output kept as control()'s;
// `spawned`, when given, receives its pid. No wait in it is without a limit, and the wait
// hook is called in each: at most 3 s for the answer and 1 s more for the tool's end.
int runTool(const char *path, const char *const args[], char *output, size_t size,
            pid_t *spawned = NULL);
// A tool's output handed to `sink` as it comes, until the tool closes it (true) or the
// monotonic `deadlineMs` passes (false); the wait hook called meanwhile.
typedef void (*ToolSink)(void *context, const char *chunk, size_t size);
bool readTool(int fd, uint64_t deadlineMs, ToolSink sink, void *context);
void callWaitHook();

// The tools runTool() stopped waiting for (tool_left.cpp): at most 8, collected by the calls
// that follow, so none stays a zombie, and ended once 10 s old.
// Room for one more, waited for until `deadlineMs` (false: none; no tool is started).
bool awaitRoom(uint64_t nowMs, uint64_t deadlineMs);
// The end of `pid` with its wait status, awaited until `deadlineMs` (false: still running).
bool awaitExit(pid_t pid, uint64_t deadlineMs, int *status);
void leave(pid_t pid, uint64_t startedMs, bool killed);

/* A tool's start (tool_start.cpp), on a thread of its own: the caller waits for the tool's output
 * alone, which ends as well when the start failed. A start still under way at the caller's limit
 * is given up: its thread ends the tool it may still get. */
class ToolStart {
public:
    ToolStart();
    ~ToolStart();
    // Copies `argv`; takes the descriptors. False: no memory, or too many arguments.
    bool take(char *const argv[], char *const env[], core::UniqueFd &null, core::UniqueFd &writer);
    static void begin(const std::shared_ptr<ToolStart> &start);
    // Once the output has ended or the time is up: the pid, or the error, and when it started.
    // False: not started yet, given up now; ask no more.
    bool result(pid_t *pid, int *error, uint64_t *startedMs);

private:
    ToolStart(const ToolStart &);
    ToolStart &operator=(const ToolStart &);
    struct Free {
        void operator()(char *text) const {
            free(text);
        }
    };
    enum { kArgumentsMax = 11 };
    static void *main(void *context);
    void spawn();

    pthread_mutex_t mutex_;
    pid_t pid_; // these five under mutex_
    int error_;
    uint64_t startedMs_;
    bool started_, abandoned_;
    unsigned count_;
    char *argv_[kArgumentsMax + 1];
    std::unique_ptr<char, Free> args_[kArgumentsMax];
    std::unique_ptr<char *[]> env_;
    core::UniqueFd null_, writer_;
};
// As many starts given up as are allowed have not returned.
bool startsLate();

} // namespace layer_tool
} // namespace display
} // namespace nbt

#endif
