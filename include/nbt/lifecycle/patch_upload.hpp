// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_LIFECYCLE_PATCH_UPLOAD_HPP
#define NBT_LIFECYCLE_PATCH_UPLOAD_HPP

#include "nbt/fs.h"
#include "nbt/package/patch.hpp"

namespace nbt {
namespace lifecycle {

/* An installed application's upload that is a patch (nbt/package/patch.hpp):
 * signed with `key`, for this compatibility id and made from the very version
 * installed here, whose asset files are as signed when it keeps them. */
core::Result<package::Patch> verifyPatchUpload(nbt_fs *fs, const char *app, const char *compat,
                                               int upload, const crypto::RsaPublicKey &key);
/* The new executable of a patch checked so, to outputFd; -1 only tries it, so
 * that what the driver approves is known to install. */
core::Status applyPatchUpload(nbt_fs *fs, const char *app, int upload, const package::Patch &patch,
                              int outputFd, void (*progress)(void *, uint64_t) = NULL);

} // namespace lifecycle
} // namespace nbt

#endif
