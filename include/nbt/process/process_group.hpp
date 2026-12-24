// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PROCESS_PROCESS_GROUP_HPP
#define NBT_PROCESS_PROCESS_GROUP_HPP

#include "nbt/fs.h"
#include "nbt/process.h"
#include "nbt/process/child_spawn.hpp"

#include <stdint.h>

namespace nbt {
namespace process {

class ProcessGroup {
public:
    static int start(nbt_fs *fs, const char *app, nbt_fs_path_kind kind, const char *slot,
                     char *const *environment, int statusFd, int mostFd, nbt_process *child,
                     uint64_t nowMs, int gamepadFd = -1, int controllerFd = -1, int holdFd = -1,
                     int diagFd = -1, int companionFd = -1, int touchFd = -1, int micFd = -1,
                     int someipFd = -1, int dsiFd = -1, int accessoryFd = -1, int wifiFd = -1,
                     int sppFd = -1, int tapFd = -1, int captureFd = -1, int hudFd = -1,
                     nbt_fs_path_kind leaseKind = NBT_FS_LEASE);
    /* `outputFd` becomes the child's stdout and stderr; -1 passes the caller's own. */
    static int start(nbt_fs *fs, const char *app, nbt_fs_path_kind kind, const char *slot,
                     char *const *environment, int statusFd, int mostFd, int outputFd,
                     const ChildSandbox *sandbox, nbt_process *child, uint64_t nowMs,
                     int gamepadFd = -1, int controllerFd = -1, int holdFd = -1, int diagFd = -1,
                     int companionFd = -1, int touchFd = -1, int micFd = -1, int someipFd = -1,
                     int dsiFd = -1, int accessoryFd = -1, int wifiFd = -1, int sppFd = -1,
                     int tapFd = -1, int captureFd = -1, int hudFd = -1,
                     nbt_fs_path_kind leaseKind = NBT_FS_LEASE);
    static int poll(nbt_process *child, uint64_t nowMs);
    static int healthy(const nbt_process *child, uint64_t nowMs, uint64_t forMs = NBT_HEALTHY_MS);
    static int signal(const nbt_process *child, int sig);
    static int stop(nbt_process *child);
    static int terminate(nbt_process *child, uint64_t nowMs);
    static int reap(nbt_process *child, uint64_t nowMs);

private:
    /* Notes a look at the child, and starts its limits again after an absence. */
    static void look(nbt_process *child, uint64_t nowMs);
    static int duplicatePrivate(int fd, bool closeOnExec);
    static void closeHandles(nbt_process *child);
    static int hasLease(const nbt_process *child);
    /* Reaps the child if it has exited, trying `tries` times 20 ms apart:
     * 0 reaped (exit recorded), 1 still running, -1 on error. */
    static int ended(nbt_process *child, unsigned tries);
    /* The child closed its ready pipe or dropped its lease: as poll, giving
     * its exit NBT_PROCESS_EXIT_GRACE_MS from the first close seen. */
    static int closing(nbt_process *child, uint64_t nowMs);
};

} // namespace process
} // namespace nbt

#endif
