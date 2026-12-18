// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_WORKER_RECEIVING_STATUS_HPP
#define NBT_WORKER_RECEIVING_STATUS_HPP

#include "nbt/storage/managed_root.hpp"
#include "nbt/worker/update_batch.hpp"

#include <stddef.h>

namespace nbt {
namespace worker {

/* The STATUS reply while a phone's upload streams (state 7, PROTOCOL.md
 * "Install progress"): the application and version the package's manifest
 * declares once that much has arrived, with the version installed here
 * ("manager" for a release), so that the install screen names it from the
 * start; `-` until then. Nothing of it is checked yet: the review is. A
 * batch's package adds `recv:<received>:<count>`. */
void receivingStatus(const storage::ManagedRoot &root, const UpdateBatch &batch, char *out,
                     size_t size);

} // namespace worker
} // namespace nbt

#endif
