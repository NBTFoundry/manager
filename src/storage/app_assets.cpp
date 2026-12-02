// SPDX-License-Identifier: MPL-2.0
/* An application's asset folders (PROTOCOL.md "Assets"): apps/<app>/assets,
 * the candidate an update writes and the backup it keeps until confirmed. */
#include "nbt/storage/app_assets.hpp"

#include "nbt/storage/path_open.hpp"
#include "nbt/storage/remove_tree.hpp"
#include "nbt/util.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

namespace {

bool assetKind(nbt_fs_path_kind kind) {
    return kind == NBT_FS_ASSETS || kind == NBT_FS_ASSETS_CANDIDATE || kind == NBT_FS_ASSETS_BACKUP;
}

int assetPath(nbt_fs *fs, nbt_fs_path_kind kind, const char *app, const char *tx,
              char path[NBT_PATH_MAX]) {
    if (!fs || !assetKind(kind)) {
        errno = EPERM;
        return -1;
    }
    return nbt_fs_path(fs, kind, app, tx, path, NBT_PATH_MAX);
}

} // namespace

int nbt_fs_assets_exists(nbt_fs *fs, nbt_fs_path_kind kind, const char *app, const char *tx) {
    char path[NBT_PATH_MAX];
    struct stat st;
    if (assetPath(fs, kind, app, tx, path)) {
        return -1;
    }
    if (lstat(path, &st)) {
        return errno == ENOENT ? 0 : -1;
    }
    return nbt::storage::SafePathOpen::privateDir(fs, path, false) ? -1 : 1;
}

int nbt_fs_assets_move(nbt_fs *fs, nbt_fs_path_kind from, nbt_fs_path_kind to, const char *app,
                       const char *tx) {
    char source[NBT_PATH_MAX], target[NBT_PATH_MAX];
    struct stat st;
    const bool allowed = (from == NBT_FS_ASSETS && to == NBT_FS_ASSETS_BACKUP) ||
                         (from == NBT_FS_ASSETS_CANDIDATE && to == NBT_FS_ASSETS) ||
                         (from == NBT_FS_ASSETS_BACKUP && to == NBT_FS_ASSETS);
    if (!allowed) {
        errno = EPERM;
        return -1;
    }
    if (assetPath(fs, from, app, tx, source) || assetPath(fs, to, app, tx, target) ||
        nbt::storage::SafePathOpen::privateDir(fs, source, false)) {
        return -1;
    }
    if (!lstat(target, &st) || errno != ENOENT) {
        errno = EEXIST;
        return -1;
    }
    return rename(source, target);
}

int nbt_fs_assets_remove(nbt_fs *fs, nbt_fs_path_kind kind, const char *app, const char *tx) {
    char path[NBT_PATH_MAX];
    struct stat st;
    if (assetPath(fs, kind, app, tx, path)) {
        return -1;
    }
    if (lstat(path, &st)) {
        return errno == ENOENT ? 0 : -1;
    }
    if (nbt::storage::SafePathOpen::privateDir(fs, path, false)) {
        return -1;
    }
    return nbt::storage::removeTree(path, strlen(path), fs->device, 0);
}

namespace nbt {
namespace storage {

int discardAssetCandidates(nbt_fs *fs, const char *app) {
    char dir[NBT_PATH_MAX];
    char found[16][33];
    int count = 0, removed = 0;
    if (nbt_fs_path(fs, NBT_FS_PROVISION_APP_ROOT, app, NULL, dir, sizeof(dir)) ||
        SafePathOpen::privateDir(fs, dir, false)) {
        return -1;
    }
    DIR *list = opendir(dir);
    if (!list) {
        return -1;
    }
    // The names first: nothing is removed from a folder being read.
    while (struct dirent *entry = readdir(list)) {
        unsigned char id[16];
        if (count < 16 && !strncmp(entry->d_name, ".assets-", 8) && strlen(entry->d_name) == 40 &&
            !nbt_hex_decode(entry->d_name + 8, id, sizeof(id))) {
            memcpy(found[count++], entry->d_name + 8, 33);
        }
    }
    closedir(list);
    for (int i = 0; i < count; ++i) {
        if (!nbt_fs_assets_remove(fs, NBT_FS_ASSETS_CANDIDATE, app, found[i])) {
            ++removed;
        }
    }
    return removed;
}

} // namespace storage
} // namespace nbt

namespace nbt {
namespace storage {

int restoreAssets(nbt_fs *fs, const char *app, const char *tx, bool hadAssets) {
    const int backup = nbt_fs_assets_exists(fs, NBT_FS_ASSETS_BACKUP, app, tx);
    if (backup < 0) {
        return -1;
    }
    if (backup) {
        return nbt_fs_assets_remove(fs, NBT_FS_ASSETS, app, NULL) ||
                       nbt_fs_assets_move(fs, NBT_FS_ASSETS_BACKUP, NBT_FS_ASSETS, app, tx)
                   ? -1
                   : 0;
    }
    if (hadAssets) {
        return nbt_fs_assets_exists(fs, NBT_FS_ASSETS, app, NULL) == 1 ? 0 : -1;
    }
    return nbt_fs_assets_remove(fs, NBT_FS_ASSETS, app, NULL);
}

} // namespace storage
} // namespace nbt
