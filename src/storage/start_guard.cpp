// SPDX-License-Identifier: MPL-2.0
#include "nbt/storage/start_guard.hpp"

#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

namespace nbt {
namespace storage {
namespace {

const char kRecord[] = "idrive-start";
const char kRecordNext[] = "idrive-start.next";
const char kCrashed[] = "idrive-crashed";
const char kShimFile[] = "hmi.env"; // docs/hmi-restart.md, "The environment file"

struct Path {
    char text[512];
    Path(const char *folder, const char *name) {
        const int n = snprintf(text, sizeof(text), "%s/%s", folder, name);
        if (n <= 0 || static_cast<size_t>(n) >= sizeof(text)) {
            text[0] = 0; // every call on it fails
        }
    }
};

bool readText(const char *path, char *text, size_t size) {
    int flags = O_RDONLY | O_NONBLOCK | O_CLOEXEC;
#ifdef O_NOFOLLOW
    flags |= O_NOFOLLOW;
#endif
    const int fd = open(path, flags);
    if (fd < 0) {
        return false;
    }
    struct stat st;
    const bool ours = !fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_uid == geteuid();
    const ssize_t n = ours ? read(fd, text, size - 1) : -1;
    close(fd);
    text[n > 0 ? n : 0] = 0;
    return n > 0;
}

/* On the disk when it returns true: on QNX an fsync commits the file system, names included. */
bool writeText(const char *folder, const char *path, const char *finalPath, const char *text,
               int size) {
    (void)unlink(path); // never through what lies there
    const int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0) {
        return false;
    }
    bool good = size > 0 && write(fd, text, static_cast<size_t>(size)) == size && !fsync(fd);
    if (good && finalPath) {
        good = !rename(path, finalPath) && !fsync(fd);
    }
#ifndef __QNX__
    const int dir = good ? open(folder, O_RDONLY | O_CLOEXEC) : -1;
    if (dir >= 0) {
        (void)fsync(dir);
        close(dir);
    }
#else
    (void)folder;
#endif
    close(fd);
    if (!good) {
        (void)unlink(path);
    }
    return good;
}

/* A file removed for good, whenever the unit stops: a removal alone reaches the disk seconds
 * later, and the file is back if the unit restarts before. Emptied of its meaning first. */
void forget(const char *path) {
    int flags = O_WRONLY | O_TRUNC | O_NONBLOCK | O_CLOEXEC;
#ifdef O_NOFOLLOW
    flags |= O_NOFOLLOW;
#endif
    const int fd = open(path, flags);
    if (fd >= 0) {
        (void)!write(fd, "v0\n", 3);
        (void)fsync(fd);
        close(fd);
    }
    (void)unlink(path);
}

bool crashNoted(const char *folder, unsigned start) {
    char text[32];
    unsigned noted = 0;
    return readText(Path(folder, kCrashed).text, text, sizeof(text)) &&
           sscanf(text, "v1 %u", &noted) == 1 && noted == start;
}

} // namespace

StartRecord guardNext(const StartRecord *last, StartEnd end) {
    StartRecord next = {GuardNormal, 0, 0, 1, 0};
    if (!last) {
        return next;
    }
    next.start = last->start + 1;
    switch (last->stage) {
    case GuardOff:
        next.stage = GuardOff;
        next.crashes = last->crashes;
        return next;
    case GuardPassive: // however that one ended: it was not the plugin
        if (last->crashes >= 2) {
            next.stage = GuardTrying;
            next.crashes = last->crashes;
        }
        return next;
    case GuardTrying:
        if (end == EndCrashed) {
            next.stage = GuardOff;
            next.crashes = last->crashes + 1;
            return next;
        }
        next.stage = GuardTrying;
        break;
    case GuardNormal:
        break;
    }
    next.points = last->points + (end == EndCrashed ? kCrashPoints : 1);
    next.crashes = last->crashes + (end == EndCrashed ? 1 : 0);
    if (next.points >= kGuardLimit) {
        next.stage = GuardPassive;
        next.points = 0;
    }
    return next;
}

bool guardRead(const char *folder, StartRecord &record) {
    char text[96];
    unsigned stage = 0;
    int pid = 0;
    if (!readText(Path(folder, kRecord).text, text, sizeof(text)) ||
        sscanf(text, "v1 %u %u %u %u %d", &stage, &record.points, &record.crashes, &record.start,
               &pid) != 5 ||
        stage > GuardOff || record.points >= kGuardLimit) {
        return false;
    }
    record.stage = static_cast<GuardStage>(stage);
    record.idrive = static_cast<pid_t>(pid);
    return true;
}

bool guardBegin(const char *folder, pid_t idrive, StartRecord &record) {
    StartRecord last;
    const bool open = guardRead(folder, last);
    record = guardNext(open ? &last : NULL,
                       open && crashNoted(folder, last.start) ? EndCrashed : EndUnknown);
    record.idrive = idrive;
    char text[96];
    const int size =
        snprintf(text, sizeof(text), "v1 %u %u %u %u %d\n", static_cast<unsigned>(record.stage),
                 record.points, record.crashes, record.start, static_cast<int>(idrive));
    if (!guardAllows(record)) {
        (void)unlink(Path(folder, kShimFile).text);
    }
    const bool written =
        writeText(folder, Path(folder, kRecordNext).text, Path(folder, kRecord).text, text, size);
    if (written) { // until then the note belongs to the record there
        guardTakeBack(folder);
    } else if (record.stage == GuardPassive) {
        guardClear(folder); // a full disk: this start alone goes without, not every one after it
    }
    return guardAllows(record);
}

void guardClear(const char *folder) {
    forget(Path(folder, kRecord).text);
    guardTakeBack(folder);
}

bool guardNoteCrash(const char *folder, unsigned start) {
    char text[32];
    const int size = snprintf(text, sizeof(text), "v1 %u\n", start);
    return writeText(folder, Path(folder, kCrashed).text, NULL, text, size);
}

void guardTakeBack(const char *folder) {
    forget(Path(folder, kCrashed).text);
}

void guardBeat(const char *path, uint64_t nowMs) {
    char text[32];
    const int size = snprintf(text, sizeof(text), "%020llu\n", // one size: written in place
                              static_cast<unsigned long long>(nowMs));
    const int fd = open(path, O_WRONLY | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0) {
        return;
    }
    (void)!write(fd, text, static_cast<size_t>(size));
    close(fd);
}

uint64_t guardBeatRead(const char *path) {
    char text[32];
    unsigned long long at = 0;
    return readText(path, text, sizeof(text)) && sscanf(text, "%llu", &at) == 1 ? at : 0;
}

} // namespace storage
} // namespace nbt
