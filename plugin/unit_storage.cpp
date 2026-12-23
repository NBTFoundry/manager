// SPDX-License-Identifier: MPL-2.0
#include "unit_storage.hpp"

#ifdef NBT_ENTRYNAV2

#include "launcher_spawn.hpp"

#include <errno.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>

namespace nbt {
namespace plugin {
namespace {
const char kFiles[] = "/var/local/data/nbt-manager";
const char kPlace[] = "/var/opt/nbt-manager";

bool sameFolder(const struct stat &a, const struct stat &b) {
    return a.st_dev == b.st_dev && a.st_ino == b.st_ino;
}
} // namespace

bool openStorage() {
    struct stat files, place;
    if (lstat(kFiles, &files) || lstat(kPlace, &place)) {
        logError("no manager files on this unit", errno);
        return false;
    }
    // Only root's own folder may bring programs in.
    if (!S_ISDIR(files.st_mode) || !S_ISDIR(place.st_mode) || files.st_uid ||
        (files.st_mode & (S_IWGRP | S_IWOTH))) {
        logError("manager files not in root's own folder", EPERM);
        return false;
    }
    if (sameFolder(files, place)) {
        return true; // iDrive restarted: mounted already
    }
    // A bind mount takes the partition's flags; a second call gives it its own.
    if (mount(kFiles, kPlace, NULL, MS_BIND, NULL)) {
        logError("cannot mount the manager files", errno);
        return false;
    }
    if (mount(NULL, kPlace, NULL, MS_BIND | MS_REMOUNT | MS_NOSUID | MS_NODEV, NULL)) {
        logError("cannot allow the manager's programs", errno);
        (void)umount2(kPlace, MNT_DETACH);
        return false;
    }
    return true;
}

} // namespace plugin
} // namespace nbt

#else

namespace nbt {
namespace plugin {
bool openStorage() {
    return true;
}
} // namespace plugin
} // namespace nbt

#endif
