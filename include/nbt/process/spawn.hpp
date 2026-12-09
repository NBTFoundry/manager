// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PROCESS_SPAWN_HPP
#define NBT_PROCESS_SPAWN_HPP

#include "nbt/core/status.hpp"

#include <sys/types.h>

namespace nbt {
namespace process {
namespace spawn {

struct ChildPlan {
    const char *executable;
    char *arguments[8];
    char *const *environment = NULL; // NULL: the caller's
    // detach(): stdout and stderr to the manager's debug log while it is on
    // (NBT_LOG_PATH), else /dev/null.
    bool debugLog = false;
    // detach(): a descriptor the child gets as kStartedFd (detachStarted()).
    int startedFd = -1;
};

// The child's end of detachStarted()'s pipe, named by "--started-fd 3".
const int kStartedFd = 3;

core::Status prepareHost(ChildPlan *plan, char *executable, const char *app, bool automatic,
                         char *testRoot, bool service = false);
core::Status detach(const ChildPlan &plan, pid_t *intermediate);
/* detach(), then wait until the child has started: it closes the pipe it gets
 * as kStartedFd ("--started-fd 3" ends its arguments) once it holds what tells
 * that it runs (an application host: its lock), or it ends. So a host started
 * counts as running at once: a stop that follows finds it. Waits at most
 * timeoutMs (a child that never says, logged); `waitedMs` gets how long. */
core::Status detachStarted(ChildPlan *plan, unsigned timeoutMs, unsigned *waitedMs = NULL);
void execChild(const ChildPlan &plan) __attribute__((noreturn));

// In the child: the descriptor of "--started-fd" (closed on exec: no program
// it starts holds it), then started() once it runs. Both safe to repeat.
void setStarted(int fd);
void started();

} // namespace spawn
} // namespace process
} // namespace nbt

#endif
