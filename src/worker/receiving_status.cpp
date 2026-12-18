// SPDX-License-Identifier: MPL-2.0
#include "nbt/worker/receiving_status.hpp"

#include "nbt/package.h"
#include "nbt/transaction.h"

#include <stdio.h>
#include <string.h>

namespace nbt {
namespace worker {

void receivingStatus(const storage::ManagedRoot &root, const UpdateBatch &batch, char *out,
                     size_t size) {
    char app[NBT_ID_MAX + 1] = "-", proposed[NBT_VERSION_MAX + 1] = "-";
    nbt_installed installed;
    const char *version = "-";
    core::Result<core::UniqueFd> fd = root.open(NBT_FS_PHONE_UPLOAD, "manager", NULL, NBT_FS_READ);
    if (!fd.ok() || nbt_package_peek_arriving(fd.value().get(), app, proposed)) {
        strcpy(app, "-");
        strcpy(proposed, "-");
    } else if (!proposed[0]) {
        strcpy(proposed, "-");
    } else if (!nbt_tx_installed(const_cast<nbt_fs *>(root.legacy()), app, &installed)) {
        version = installed.version;
    }
    if (batch.phase != BatchPhase::Receiving) {
        snprintf(out, size, "STATUS\t7\t%s\t%s\t%s\t0\t-\tReceiving the package\n", app, version,
                 proposed);
        return;
    }
    // A batch's package: its place among them (PROTOCOL.md "Update batches").
    snprintf(out, size,
             "STATUS\t7\t%s\t%s\t%s\t0\t-\tReceiving the package\t-\tperm:0:0\trecv:%u:%u\n", app,
             version, proposed, batch.received, batch.total);
}

} // namespace worker
} // namespace nbt
