// SPDX-License-Identifier: MPL-2.0
#include "nbt/fs.h"

#include "nbt/storage/path_open.hpp"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

namespace {

using nbt::storage::SafePathOpen;

void describeDirFailure(const nbt_hmi_fs *h, const char *path, const char *label, int saved,
                        char *detail, size_t detailSize) {
    if (!detail || !detailSize) {
        return;
    }
    struct stat st;
    if (lstat(path, &st)) {
        snprintf(detail, detailSize, "HMI layout: %s cannot be inspected (errno %d)", label, errno);
        return;
    }
    if (S_ISLNK(st.st_mode)) {
        snprintf(detail, detailSize, "HMI layout: %s is a symbolic link", label);
        return;
    }
    if (!S_ISDIR(st.st_mode)) {
        snprintf(detail, detailSize, "HMI layout: %s is not a directory (mode %04o)", label,
                 static_cast<unsigned>(st.st_mode) & 07777u);
        return;
    }
    if (st.st_dev != h->device) {
        snprintf(detail, detailSize, "HMI layout: %s is on another filesystem", label);
        return;
    }
    if (st.st_uid != h->owner) {
        snprintf(detail, detailSize, "HMI layout: %s owned by uid %lu (expected %lu)", label,
                 static_cast<unsigned long>(st.st_uid), static_cast<unsigned long>(h->owner));
        return;
    }
    if (!SafePathOpen::carModeSafe(&st)) {
        snprintf(detail, detailSize, "HMI layout: %s writable by other users (mode %04o, gid %lu)",
                 label, static_cast<unsigned>(st.st_mode) & 07777u,
                 static_cast<unsigned long>(st.st_gid));
        return;
    }
    snprintf(detail, detailSize, "HMI layout: %s failed safety check (errno %d)", label, saved);
}

void describeFileFailure(const nbt_hmi_fs *h, const char *path, const char *dirLabel,
                         const char *name, int saved, char *detail, size_t detailSize) {
    if (!detail || !detailSize) {
        return;
    }
    struct stat st;
    if (lstat(path, &st)) {
        snprintf(detail, detailSize, "HMI layout: %s/%s cannot be inspected (errno %d)", dirLabel,
                 name, errno);
        return;
    }
    if (S_ISLNK(st.st_mode)) {
        snprintf(detail, detailSize, "HMI layout: %s/%s is a symbolic link", dirLabel, name);
        return;
    }
    if (!S_ISREG(st.st_mode)) {
        snprintf(detail, detailSize, "HMI layout: %s/%s is not a regular file (mode %04o)",
                 dirLabel, name, static_cast<unsigned>(st.st_mode) & 07777u);
        return;
    }
    if (st.st_dev != h->device) {
        snprintf(detail, detailSize, "HMI layout: %s/%s is on another filesystem", dirLabel, name);
        return;
    }
    if (st.st_uid != h->owner) {
        snprintf(detail, detailSize, "HMI layout: %s/%s owned by uid %lu (expected %lu)", dirLabel,
                 name, static_cast<unsigned long>(st.st_uid), static_cast<unsigned long>(h->owner));
        return;
    }
    if (st.st_nlink != 1) {
        snprintf(detail, detailSize, "HMI layout: %s/%s has %lu links", dirLabel, name,
                 static_cast<unsigned long>(st.st_nlink));
        return;
    }
    if (st.st_mode & 0022) {
        snprintf(detail, detailSize, "HMI layout: %s/%s writable by other users (mode %04o)",
                 dirLabel, name, static_cast<unsigned>(st.st_mode) & 07777u);
        return;
    }
    snprintf(detail, detailSize, "HMI layout: %s/%s failed safety check (errno %d)", dirLabel, name,
             saved);
}

int failDetail(char *detail, size_t detailSize, const char *text, int error) {
    if (detail && detailSize) {
        snprintf(detail, detailSize, "%s", text);
    }
    errno = error;
    return -1;
}

} // namespace

int nbt_hmi_entries_check(nbt_hmi_fs *h, int temporary, char *detail, size_t detail_size) {
    char plugins[NBT_PATH_MAX], directory[NBT_PATH_MAX], file[NBT_PATH_MAX];
    if (detail && detail_size) {
        *detail = 0;
    }
    if (!h || (temporary != 0 && temporary != 1)) {
        return failDetail(detail, detail_size, "HMI layout: invalid plugin check", EPERM);
    }
    if (SafePathOpen::checkOwnedDir(h->device, h->owner, h->inode, h->root, true, false)) {
        const int saved = errno ? errno : EPERM;
        return failDetail(detail, detail_size, "HMI layout: plugin folder changed while checked",
                          saved);
    }
    const char *dirName = temporary ? ".NbtManager.setup" : "NbtManager";
    const char *dirLabel = temporary ? "Plugins/.NbtManager.setup" : "Plugins/NbtManager";
    if (snprintf(plugins, sizeof(plugins), "%s/Plugins", h->root) >= NBT_PATH_MAX ||
        snprintf(directory, sizeof(directory), "%s/%s", plugins, dirName) >= NBT_PATH_MAX) {
        return failDetail(detail, detail_size, "HMI layout: plugin path too long", EPERM);
    }
    if (SafePathOpen::checkOwnedDir(h->device, h->owner, h->inode, plugins, false, false)) {
        const int saved = errno;
        if (saved == ENOENT) {
            return 0;
        }
        describeDirFailure(h, plugins, "Plugins", saved, detail, detail_size);
        errno = saved ? saved : EPERM;
        return -1;
    }
    if (SafePathOpen::checkOwnedDir(h->device, h->owner, h->inode, directory, false, false)) {
        const int saved = errno;
        if (saved == ENOENT) {
            return 0;
        }
        describeDirFailure(h, directory, dirLabel, saved, detail, detail_size);
        errno = saved ? saved : EPERM;
        return -1;
    }
    DIR *dir = opendir(directory);
    if (!dir) {
        const int saved = errno;
        if (detail && detail_size) {
            snprintf(detail, detail_size, "HMI layout: %s cannot be read (errno %d)", dirLabel,
                     saved);
        }
        errno = saved ? saved : EPERM;
        return -1;
    }
    errno = 0;
    for (struct dirent *entry = NULL; (entry = readdir(dir)) != NULL; errno = 0) {
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) {
            continue;
        }
        unsigned i = 0;
        const char *role = NULL;
        for (; i < NBT_HMI_FILES; ++i) {
            role = nbt_hmi_name(i);
            if (role && !strcmp(entry->d_name, role)) {
                break;
            }
        }
        if (i == NBT_HMI_FILES) {
            if (detail && detail_size) {
                snprintf(detail, detail_size, "HMI layout: unexpected file in %s", dirLabel);
            }
            closedir(dir);
            errno = EPERM;
            return -1;
        }
        if (SafePathOpen::checkOwnedDir(h->device, h->owner, h->inode, h->root, true, false)) {
            const int saved = errno ? errno : EPERM;
            closedir(dir);
            return failDetail(detail, detail_size,
                              "HMI layout: plugin folder changed while checked", saved);
        }
        if (snprintf(file, sizeof(file), "%s/%s", directory, role) >= NBT_PATH_MAX) {
            closedir(dir);
            return failDetail(detail, detail_size, "HMI layout: plugin file path too long", EPERM);
        }
        if (SafePathOpen::checkOwnedFile(h->device, h->owner, file)) {
            const int saved = errno;
            describeFileFailure(h, file, dirLabel, role, saved, detail, detail_size);
            closedir(dir);
            errno = EPERM;
            return -1;
        }
    }
    if (errno) {
        const int saved = errno;
        if (detail && detail_size) {
            snprintf(detail, detail_size, "HMI layout: %s read failed (errno %d)", dirLabel, saved);
        }
        closedir(dir);
        errno = saved;
        return -1;
    }
    if (closedir(dir)) {
        const int saved = errno;
        if (detail && detail_size) {
            snprintf(detail, detail_size, "HMI layout: %s close failed (errno %d)", dirLabel,
                     saved);
        }
        errno = saved ? saved : EPERM;
        return -1;
    }
    return 1;
}

int nbt_hmi_entries(nbt_hmi_fs *h, int temporary) {
    return nbt_hmi_entries_check(h, temporary, NULL, 0);
}
