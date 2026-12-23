// SPDX-License-Identifier: MPL-2.0
/* A program started from inside iDrive's process: default signals, an empty
 * mask, and nothing of iDrive's but the three descriptors given. QNX: spawn();
 * Linux (EntryNav2): vfork(), which copies none of iDrive's memory and tells
 * why a program did not run (glibc 2.15's posix_spawn() does not).
 * STL-free, no heap of ours. */
#ifndef NBT_PLUGIN_SPAWN_HPP
#define NBT_PLUGIN_SPAWN_HPP

#include <sys/types.h>

namespace nbt {
namespace plugin {

/* Its pid, or -1 with errno. `detached`: a process group of its own, and no
 * one waits for it. Otherwise the caller reaps it (waitpid). */
pid_t pluginSpawn(const char *path, const int fds[3], char *const argv[], char *const env[],
                  bool detached);

} // namespace plugin
} // namespace nbt

#endif
