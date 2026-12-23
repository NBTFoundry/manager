// SPDX-License-Identifier: MPL-2.0
#include "nbt/storage/unit_storage.hpp"

#ifdef NBT_ENTRYNAV2

#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdio.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <unistd.h>

namespace nbt {
namespace storage {
namespace {

const char kFiles[] = "/var/local/data/nbt-manager";
const char kPlace[] = "/var/opt/nbt-manager";
const char kStarts[] = "/var/local/data/nbt-manager/plugin-starts"; // one digit: failed so far
const char kStartsNew[] = "/var/local/data/nbt-manager/plugin-starts.new";
const char kFailedMax = 3;

bool sameFolder(const struct stat &a, const struct stat &b) {
    return a.st_dev == b.st_dev && a.st_ino == b.st_ino;
}

bool makeFolder(const char *path, mode_t mode) {
    return !mkdir(path, mode) || errno == EEXIST;
}

int failedStarts() {
    char digit = '0';
    const int fd = open(kStarts, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) {
        return 0;
    }
    const bool good = read(fd, &digit, 1) == 1 && digit >= '0' && digit <= '9';
    close(fd);
    return good ? digit - '0' : 0;
}

void setFailedStarts(int count) {
    const char digit = static_cast<char>('0' + count);
    const int fd = open(kStartsNew, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) {
        return;
    }
    const bool good = write(fd, &digit, 1) == 1 && !fsync(fd);
    if (close(fd) || !good || rename(kStartsNew, kStarts)) {
        (void)unlink(kStartsNew);
    }
}

} // namespace

const char *openUnitStorage() {
    if (symlink("/dev/shm", "/dev/shmem") && errno != EEXIST) {
        return "cannot name the memory folder";
    }
    struct stat files, place;
    if (lstat(kFiles, &files) || lstat(kPlace, &place)) {
        return "no manager files on this unit";
    }
    // Only root's own folder may bring programs in.
    if (!S_ISDIR(files.st_mode) || !S_ISDIR(place.st_mode) || files.st_uid ||
        (files.st_mode & (S_IWGRP | S_IWOTH))) {
        errno = EPERM;
        return "manager files not in root's own folder";
    }
    if (sameFolder(files, place)) {
        return NULL; // iDrive restarted: mounted already
    }
    // A bind mount takes the partition's flags; a second call gives it its own.
    if (mount(kFiles, kPlace, NULL, MS_BIND, NULL)) {
        return "cannot mount the manager files";
    }
    if (mount(NULL, kPlace, NULL, MS_BIND | MS_REMOUNT | MS_NOSUID | MS_NODEV, NULL)) {
        const int saved = errno;
        (void)umount2(kPlace, MNT_DETACH);
        errno = saved;
        return "cannot allow the manager's programs";
    }
    return NULL;
}

const char *createUnitStorage() {
    if (!makeFolder("/var/opt", 0755) || !makeFolder(kPlace, 0700)) {
        return "cannot make the manager folder on the system partition";
    }
    if (!makeFolder(kFiles, 0700)) {
        return "cannot make the manager folder on the data partition";
    }
    pluginStartProven();
    return openUnitStorage();
}

bool pluginStartAllowed() {
    const int failed = failedStarts();
    const bool allowed = failed < kFailedMax;
    setFailedStarts(allowed ? failed + 1 : kFailedMax - 1);
    return allowed;
}

void pluginStartProven() {
    (void)unlink(kStarts);
}

} // namespace storage
} // namespace nbt

#else

#include <stddef.h>

namespace nbt {
namespace storage {
const char *openUnitStorage() {
    return NULL;
}
const char *createUnitStorage() {
    return NULL;
}
bool pluginStartAllowed() {
    return true;
}
void pluginStartProven() {
}
} // namespace storage
} // namespace nbt

#endif
