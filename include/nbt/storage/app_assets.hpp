// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_STORAGE_APP_ASSETS_HPP
#define NBT_STORAGE_APP_ASSETS_HPP

#include "nbt/fs.h"

namespace nbt {
namespace storage {

/* Removes the asset folders interrupted updates were writing
 * (apps/<app>/.assets-<tx>), as nbt_fs_discard_tx does with its transaction
 * folders. The folders removed, or -1. */
int discardAssetCandidates(nbt_fs *fs, const char *app);

/* Puts an application's assets back as they were before transaction `tx`
 * (recovery; PROTOCOL.md "Assets"): its backup when there is one; else the
 * previous folder was never moved (`hadAssets`: it must be there), or there
 * was none and whatever is installed came with the update. 0 or -1. */
int restoreAssets(nbt_fs *fs, const char *app, const char *tx, bool hadAssets);

} // namespace storage
} // namespace nbt

#endif
