// SPDX-License-Identifier: MPL-2.0
#include "nbt/storage/unit_storage.hpp"

#ifdef NBT_ENTRYNAV2

#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <unistd.h>

namespace nbt {
namespace storage {
namespace {

const char kFiles[] = "/var/local/data/nbt-manager";
const char kPlace[] = "/var/opt/nbt-manager";
const char kStarts[] = "/var/local/data/nbt-manager/plugin-starts"; // "<count> <boot id>"
const char kStartsNew[] = "/var/local/data/nbt-manager/plugin-starts.new";
const char kBootId[] = "/proc/sys/kernel/random/boot_id";
const size_t kBootIdSize = 36;

bool sameFolder(const struct stat &a, const struct stat &b) {
    return a.st_dev == b.st_dev && a.st_ino == b.st_ino;
}

bool makeFolder(const char *path, mode_t mode) {
    return !mkdir(path, mode) || errno == EEXIST;
}

// "" when it cannot be read: every start then counts as one of the same boot.
void bootId(char (&out)[kBootIdSize + 1]) {
    memset(out, 0, sizeof(out));
    const int fd = open(kBootId, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return;
    }
    if (read(fd, out, kBootIdSize) != static_cast<ssize_t>(kBootIdSize)) {
        out[0] = 0;
    }
    close(fd);
}

int failedStarts(const char *boot, bool &sameBoot) {
    char line[2 + kBootIdSize + 1] = {};
    sameBoot = true;
    const int fd = open(kStarts, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) {
        return 0;
    }
    const ssize_t n = read(fd, line, sizeof(line) - 1);
    close(fd);
    if (n < 1 || line[0] < '0' || line[0] > '9') {
        return 0;
    }
    if (n == 1) { // up to 0.54.1: a digit alone, one per start
        sameBoot = false;
        return (line[0] - '0') * 2;
    }
    sameBoot = !boot[0] || !strcmp(line + 2, boot);
    return line[0] - '0';
}

void setFailedStarts(int count, const char *boot) {
    char line[2 + kBootIdSize + 1];
    const int size = snprintf(line, sizeof(line), "%d %s", count, boot);
    const int fd = open(kStartsNew, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) {
        return;
    }
    const bool good = write(fd, line, static_cast<size_t>(size)) == size && !fsync(fd);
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
    char boot[kBootIdSize + 1];
    bool sameBoot = true, allowed = false;
    bootId(boot);
    const int failed = failedStarts(boot, sameBoot);
    setFailedStarts(pluginStartCount(failed, sameBoot, allowed), boot);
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
