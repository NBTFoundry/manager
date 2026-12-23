// SPDX-License-Identifier: MPL-2.0
/* Where the manager's root really is, once per worker start in the debug log.
 * The car's `mount` output (nbt-inventory-5) shows no /var, only /var/pps, so
 * which filesystem holds /var/opt/nbt-manager, and how much room it has, is
 * not known: this line is the car's own answer. The QNX 6.5 VM only showed
 * that the calls work: devctl(DCMD_FSYS_MOUNTED_ON/_AT) on a descriptor of a
 * qnx6 directory names its device and mount point, statvfs its type, and on
 * /dev/shmem both fail (ENOTTY), so each failure is logged as such. The VM
 * says nothing about the car's layout. */
#include "nbt/worker/storage_report.hpp"

#include "nbt/transaction.h"

#include "nbt/log.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#ifdef __QNX__
#include <devctl.h>
#include <sys/dcmd_blk.h>
#else
#include <mntent.h>
#endif

namespace nbt {
namespace worker {
namespace {

void describeVar(char *out, size_t size) {
    struct stat st;
    char target[256];
    if (lstat("/var", &st)) {
        snprintf(out, size, "/var: lstat errno %d", errno);
    } else if (S_ISLNK(st.st_mode)) {
        const ssize_t n = readlink("/var", target, sizeof(target) - 1);
        target[n > 0 ? n : 0] = 0;
        snprintf(out, size, "/var is a link to %s", n > 0 ? target : "?");
    } else {
        snprintf(out, size, "/var is a %s", S_ISDIR(st.st_mode) ? "directory" : "file");
    }
}

void describeMount(const char *root, char *out, size_t size) {
#ifdef __QNX__
    char on[256] = "", at[256] = "";
    const int fd = open(root, O_RDONLY);
    if (fd < 0) {
        snprintf(out, size, "open errno %d", errno);
        return;
    }
    const int onError = devctl(fd, DCMD_FSYS_MOUNTED_ON, on, sizeof(on), NULL);
    const int atError = devctl(fd, DCMD_FSYS_MOUNTED_AT, at, sizeof(at), NULL);
    close(fd);
    on[sizeof(on) - 1] = at[sizeof(at) - 1] = 0;
    char onText[32], atText[32];
    snprintf(onText, sizeof(onText), "? (errno %d)", onError);
    snprintf(atText, sizeof(atText), "? (errno %d)", atError);
    snprintf(out, size, "on %s at %s", onError ? onText : on, atError ? atText : at);
#else
    // The last mount of the longest path above the root is the one in use.
    snprintf(out, size, "? on ? at ?");
    FILE *mounts = setmntent("/proc/self/mounts", "r");
    size_t best = 0;
    while (struct mntent *entry = mounts ? getmntent(mounts) : NULL) {
        const size_t length = strlen(entry->mnt_dir);
        const bool above = !strncmp(root, entry->mnt_dir, length) &&
                           (length == 1 || !root[length] || root[length] == '/');
        if (above && length >= best) {
            best = length;
            snprintf(out, size, "%s on %s at %s", entry->mnt_type, entry->mnt_fsname,
                     entry->mnt_dir);
        }
    }
    if (mounts) {
        endmntent(mounts);
    }
#endif
}

} // namespace

void clearLeftovers(nbt_fs *fs) {
    char names[NBT_APP_LIST_MAX][NBT_APP_NAME_MAX + 1];
    const int apps = nbt_fs_list_apps(fs, names);
    for (int i = 0; i < apps; ++i) {
        const int removed = nbt_tx_prune(fs, names[i]);
        if (removed > 0) {
            nbt_logf("storage: %d previous version(s) of %s removed", removed, names[i]);
        }
        if (nbt_fs_exists(fs, NBT_FS_UPLOAD, names[i], NULL) == 1 &&
            !nbt_fs_unlink(fs, NBT_FS_UPLOAD, names[i], NULL)) {
            nbt_logf("storage: a package left for %s removed", names[i]);
        }
    }
    (void)nbt_fs_unlink(fs, NBT_FS_SESSION_UPLOAD, "manager", NULL);
    (void)nbt_fs_unlink(fs, NBT_FS_PHONE_UPLOAD, "manager", NULL);
}

void logStorage(const char *root) {
    char mount[600], var[300], real[PATH_MAX];
    struct statvfs vfs;
    describeMount(root, mount, sizeof(mount));
    describeVar(var, sizeof(var));
    if (!realpath(root, real)) {
        snprintf(real, sizeof(real), "? (errno %d)", errno);
    }
    if (statvfs(root, &vfs)) {
        nbt_logf("storage %s: %s, real path %s; statvfs errno %d; %s", root, mount, real, errno,
                 var);
        return;
    }
    const uint64_t unit = vfs.f_frsize ? vfs.f_frsize : vfs.f_bsize;
    const unsigned long long freeMiB =
        static_cast<unsigned long long>((static_cast<uint64_t>(vfs.f_bavail) * unit) >> 20);
    const unsigned long long totalMiB =
        static_cast<unsigned long long>((static_cast<uint64_t>(vfs.f_blocks) * unit) >> 20);
#ifdef __QNX__
    char typed[sizeof(mount) + 17];
    snprintf(typed, sizeof(typed), "%.15s %s", vfs.f_basetype, mount);
#else
    const char *typed = mount;
#endif
    nbt_logf("storage %s: %s, real path %s; %llu MiB free of %llu MiB%s; %s", root, typed, real,
             freeMiB, totalMiB, (vfs.f_flag & ST_RDONLY) ? ", read-only" : "", var);
}

} // namespace worker
} // namespace nbt
