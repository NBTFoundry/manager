// SPDX-License-Identifier: MPL-2.0
/* An update's candidate (InstalledRecord::copyCandidate): the executable and
 * its asset files, written from the verified upload. */
#include "nbt/model/installed_record.hpp"

#include "nbt/install_progress.h"

#include <errno.h>
#include <sys/stat.h>
#include <unistd.h>

namespace nbt {
namespace model {

int InstalledRecord::copyCandidate(nbt_fs *fs, const char *app, const char *tx, int upload,
                                   const nbt_package *package) {
    const int fd = nbt_fs_open(fs, NBT_FS_CANDIDATE, app, tx, NBT_FS_CREATE);
    if (fd < 0) {
        return -1;
    }
    // Decompressed when stored so (NBTMGR2), its digest checked again.
    nbt_install_step(NBT_STEP_DECOMPRESS, package->stored_size);
    if (nbt_package_copy_payload(upload, package, fd, nbt_install_progress, NULL) ||
        fchmod(fd, 0700)) {
        close(fd);
        errno = EIO;
        return -1;
    }
    char assets[NBT_PATH_MAX]; // then its asset files, next to it
    if (package->assets_size &&
        (nbt_fs_path(fs, NBT_FS_ASSETS_CANDIDATE, app, tx, assets, sizeof(assets)) ||
         nbt_package_copy_assets(upload, package, assets, nbt_install_progress, NULL))) {
        close(fd);
        errno = EIO;
        return -1;
    }
    nbt_install_step(NBT_STEP_MOVE, 0); // on the flash, then in its place (nbt_tx_begin)
    if (fsync(fd)) {
        close(fd);
        errno = EIO;
        return -1;
    }
    return close(fd);
}

} // namespace model
} // namespace nbt
