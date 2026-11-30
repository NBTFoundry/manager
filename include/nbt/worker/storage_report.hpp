// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_WORKER_STORAGE_REPORT_HPP
#define NBT_WORKER_STORAGE_REPORT_HPP

#include "nbt/fs.h"

namespace nbt {
namespace worker {

/* One debug log line on the filesystem holding `root`: type, device, mount
 * point, real path, free and total space, and whether /var is a link. */
void logStorage(const char *root);
/* Nothing piles up on the manager's partition: removes the previous
 * executables that updates before 0.13.1 left behind for good, and any
 * package an earlier worker was sent and never installed. A manager release
 * waiting to be staged is the launcher's, and stays. At the worker's start. */
void clearLeftovers(nbt_fs *fs);

} // namespace worker
} // namespace nbt

#endif
