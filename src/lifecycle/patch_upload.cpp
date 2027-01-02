// SPDX-License-Identifier: MPL-2.0
#include "nbt/lifecycle/patch_upload.hpp"

#include "nbt/core/unique_fd.hpp"
#include "nbt/storage/asset_tree.hpp"
#include "nbt/transaction.h"
#include "nbt/util.h"

#include <errno.h>
#include <string.h>

namespace nbt {
namespace lifecycle {
namespace {

core::Result<package::Patch> refused(const char *message) {
    return core::Result<package::Patch>::failure(core::Status::error(EINVAL, message));
}

} // namespace

core::Result<package::Patch> verifyPatchUpload(nbt_fs *fs, const char *app, const char *compat,
                                               int upload, const crypto::RsaPublicKey &key) {
    core::Result<package::Patch> verified = package::verifyPatch(upload, key, false);
    if (!verified.ok()) {
        return verified;
    }
    const package::Patch &patch = verified.value();
    if (strcmp(patch.target.app, app) || strcmp(patch.target.compatibility, compat)) {
        return refused("application or compatibility mismatch");
    }
    nbt_installed installed;
    char hex[65];
    if (nbt_tx_installed(fs, app, &installed) || nbt_hex(patch.baseHash, 32, hex, sizeof(hex)) ||
        strcmp(hex, installed.sha256)) {
        return refused("not a patch of the installed version");
    }
    if (patch.target.assets_kept) {
        unsigned char tree[32];
        if (nbt_hex(patch.target.assets_hash, 32, hex, sizeof(hex)) ||
            strcmp(hex, installed.assets) || storage::assetTreeDigest(fs, app, tree) ||
            memcmp(tree, patch.assetsTree, sizeof(tree))) {
            return refused("the installed files are not the patch's");
        }
    }
    return verified;
}

core::Status applyPatchUpload(nbt_fs *fs, const char *app, int upload, const package::Patch &patch,
                              int outputFd, void (*progress)(void *, uint64_t)) {
    core::UniqueFd base(nbt_fs_open(fs, NBT_FS_ACTIVE, app, NULL, NBT_FS_READ));
    // The install compared the installed file with its record just before.
    if (outputFd < 0 && !package::isPatchBase(base.get(), patch)) {
        return core::Status::error(EINVAL, "not a patch of the installed version");
    }
    return package::applyPatch(upload, patch, base.get(), outputFd, progress, NULL);
}

} // namespace lifecycle
} // namespace nbt
