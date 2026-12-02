// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/phone_wake.hpp"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
namespace nbt {
namespace gui {
namespace {
bool idValid(const char *id) {
    if (!id || strlen(id) != 32) {
        return false;
    }
    for (unsigned i = 0; i < 32; ++i) {
        if (!((id[i] >= '0' && id[i] <= '9') || (id[i] >= 'a' && id[i] <= 'f'))) {
            return false;
        }
    }
    return true;
}
int openPrivate(const char *path, bool writing) {
    int flags = writing ? O_RDWR | O_CREAT : O_RDONLY;
#ifdef O_NOFOLLOW
    flags |= O_NOFOLLOW;
#endif
    const int fd = open(path, flags | O_NONBLOCK, 0600);
    if (fd < 0) {
        return -1;
    }
    struct stat st, named;
    bool valid = !fcntl(fd, F_SETFD, FD_CLOEXEC) && !fstat(fd, &st) && !lstat(path, &named);
    bool oneName = valid && st.st_nlink == 1;
#ifdef __QNXNTO__
    // Persistent managed-root files still require exactly one name.
    if (valid && !strncmp(path, "/dev/shmem/", 11)) {
        // A /dev/shmem object's link count is one for its name plus one per
        // open descriptor, anybody's (QNX 6.5 SP1 VM: 2, 3, 4 with one, two,
        // three opens; link() fails with EXDEV). A bound on it refuses the
        // file whenever two others read it at that moment (car, 0.13.0: the
        // GUI's liveness write, EPERM, and the GUI ended).
        oneName = st.st_nlink >= 1;
    }
#endif
    valid = valid && S_ISREG(st.st_mode) && S_ISREG(named.st_mode) && st.st_uid == geteuid() &&
            oneName && !(st.st_mode & 0077) && st.st_dev == named.st_dev &&
            st.st_ino == named.st_ino;
    if (!valid) {
        close(fd);
        return -1;
    }
    return fd;
}
} // namespace

int privateRecordOpen(const char *path, bool writing) {
    return openPrivate(path, writing);
}

bool phoneDoorClaim(const char *path) {
    const int fd = openPrivate(path, true);
    if (fd < 0) {
        return false;
    }
    char value[2] = {};
    const ssize_t n = read(fd, value, sizeof(value));
    const bool valid = !n || (n == 1 && value[0] >= '0' && value[0] < '3');
    if (!n) {
        value[0] = '0';
    }
    ++value[0];
    const bool result =
        valid && lseek(fd, 0, SEEK_SET) == 0 && write(fd, value, 1) == 1 && !ftruncate(fd, 1);
    return close(fd) == 0 && result;
}
bool phoneDoorGiveBack(const char *path) {
    const int fd = openPrivate(path, true);
    if (fd < 0) {
        return false;
    }
    char value = 0;
    const bool taken = pread(fd, &value, 1, 0) == 1 && value > '0' && value <= '3';
    --value;
    const bool ok = taken && pwrite(fd, &value, 1, 0) == 1 && !ftruncate(fd, 1);
    return close(fd) == 0 && ok;
}
bool bootOnceClaim(const char *path) {
    const int fd = openPrivate(path, true);
    if (fd < 0) {
        return false;
    }
    char value = 0;
    const bool first = read(fd, &value, 1) == 0 && write(fd, "1", 1) == 1;
    return close(fd) == 0 && first;
}
bool phoneDoorReset(const char *path) {
    const int fd = openPrivate(path, true);
    if (fd < 0) {
        return false;
    }
    const bool ok = write(fd, "0", 1) == 1 && !ftruncate(fd, 1);
    return close(fd) == 0 && ok;
}
bool flagRecordSet(const char *path, char value) {
    const int fd = value >= '1' && value <= '9' ? openPrivate(path, true) : -1;
    if (fd < 0) {
        return false;
    }
    const bool ok = pwrite(fd, &value, 1, 0) == 1 && !ftruncate(fd, 1);
    return close(fd) == 0 && ok;
}
char flagRecordTakeValue(const char *path) {
    const int fd = openPrivate(path, false);
    if (fd < 0) {
        return 0;
    }
    char value = 0;
    const bool set = pread(fd, &value, 1, 0) == 1 && value >= '1' && value <= '9';
    close(fd);
    if (!set) {
        return 0;
    }
    const int writer = openPrivate(path, true);
    const bool taken = writer >= 0 && pwrite(writer, "0", 1, 0) == 1;
    return (writer < 0 || close(writer) == 0) && taken ? value : 0;
}
const char *selfTestStartPath() {
#ifdef NBT_TESTING
    const char *path = getenv("NBT_TEST_SELFTEST_START");
    if (path) {
        return path;
    }
#endif
    return kSelfTestStartPath;
}
const char *shortcutHandoverPath() {
#ifdef NBT_TESTING
    const char *path = getenv("NBT_TEST_SHORTCUT_HANDOVER");
    if (path) {
        return path;
    }
#endif
    return kShortcutHandoverPath;
}
const char *doorStartsPath() {
#ifdef NBT_TESTING
    const char *path = getenv("NBT_TEST_DOOR_STARTS");
    if (path) {
        return path;
    }
#endif
    return kDoorStartsPath;
}
const char *autostartHandoverPath() {
#ifdef NBT_TESTING
    const char *path = getenv("NBT_TEST_AUTOSTART_HANDOVER");
    if (path) {
        return path;
    }
#endif
    return kAutostartHandoverPath;
}
const char *phoneWakeName(PhoneWakeState state) {
    const char *const names[] = {"opening", "open", "busy", "moving", "off"};
    const unsigned i = static_cast<unsigned>(state);
    return i < 5 ? names[i] : "busy";
}
bool phoneWakeRead(const char *path, PhoneWake &wake) {
    const int fd = openPrivate(path, false);
    if (fd < 0) {
        return false;
    }
    char text[128];
    ssize_t n;
    do {
        n = read(fd, text, sizeof(text) - 1);
    } while (n < 0 && errno == EINTR);
    const bool closed = close(fd) == 0;
    if (!closed || n <= 0 || n >= static_cast<ssize_t>(sizeof(text) - 1) ||
        memchr(text, 0, static_cast<size_t>(n))) {
        return false;
    }
    return phoneWakeParse(text, static_cast<size_t>(n), wake);
}
namespace {
bool consume(const char *&p, const char *literal) {
    const size_t n = strlen(literal);
    if (strncmp(p, literal, n)) {
        return false;
    }
    p += n;
    return true;
}
bool number(const char *&p, uint64_t &value) {
    const char *start = p;
    value = 0;
    while (*p >= '0' && *p <= '9') {
        const unsigned digit = static_cast<unsigned>(*p - '0');
        if (p - start >= 20 || value > (UINT64_MAX - digit) / 10) {
            return false;
        }
        value = value * 10 + digit;
        ++p;
    }
    return p != start && (p - start == 1 || *start != '0');
}
} // namespace
bool phoneWakeParse(const char *input, size_t size, PhoneWake &wake) {
    if (!input || !size || size >= 128 || memchr(input, 0, size)) {
        return false;
    }
    char text[128];
    memcpy(text, input, size);
    text[size] = 0;
    const char *p = text;
    if (!consume(p, "NBTWAKE1\nid=") || strlen(p) < 32) {
        return false;
    }
    memcpy(wake.id, p, 32);
    wake.id[32] = 0;
    p += 32;
    if (!idValid(wake.id) || !consume(p, "\nwhen=") || !number(p, wake.when) ||
        !consume(p, "\nstate=") || *p < '0' || *p > '4') {
        return false;
    }
    wake.state = static_cast<PhoneWakeState>(*p++ - '0');
    return consume(p, "\n") && !*p;
}
bool phoneWakeWrite(const char *path, const PhoneWake &wake) {
    if (!idValid(wake.id) || static_cast<unsigned>(wake.state) > 4) {
        return false;
    }
    const int fd = openPrivate(path, true);
    if (fd < 0) {
        return false;
    }
    char text[128];
    const int n =
        snprintf(text, sizeof(text), "NBTWAKE1\nid=%s\nwhen=%llu\nstate=%u\n", wake.id,
                 static_cast<unsigned long long>(wake.when), static_cast<unsigned>(wake.state));
    ssize_t written;
    do {
        written = write(fd, text, static_cast<size_t>(n));
    } while (written < 0 && errno == EINTR);
    const bool ok = written == n && !ftruncate(fd, n);
    return close(fd) == 0 && ok;
}
PhoneWakeState phoneWakeRule(bool enabled, bool known, unsigned speed, uint64_t speedMs, bool alone,
                             bool safe, uint64_t contextMs, bool open, uint64_t now) {
    if (!enabled) {
        return WakeOff;
    }
    if (!known || speed || now < speedMs || now - speedMs > 3000) {
        return WakeMoving;
    }
    if (open) {
        return WakeOpen;
    }
    if (!alone || !safe || now < contextMs || now - contextMs > 3000) {
        return WakeBusy;
    }
    return WakeOpening;
}
bool phoneCarValue(const char *json, const char *key, unsigned &value) {
    if (!json || !key || strlen(json) > 64) {
        return false;
    }
    const char *p = json;
    uint64_t number64;
    if (!consume(p, "{\"") || !consume(p, key) || !consume(p, "\":") || !number(p, number64) ||
        number64 > 65535 || !consume(p, "}") || *p) {
        return false;
    }
    value = static_cast<unsigned>(number64);
    return true;
}
bool phoneSpeed(const char *json, unsigned &speed) {
    return phoneCarValue(json, "speedActual", speed);
}
bool phoneParking(int gear, int pdc) {
    return gear == 2 || pdc == 1;
}
bool phoneCarText(const unsigned short *value, char *out, size_t size) {
    if (!value || !out) {
        return false;
    }
    for (size_t i = 0; i < size; ++i) {
        if (!value[i]) {
            out[i] = 0;
            return true;
        }
        out[i] = value[i] < 32 || value[i] > 126 ? '?' : static_cast<char>(value[i]);
    }
    return false;
}
bool phoneContextRead(const char *json, int &context) {
    const char prefix[] = "{\"graphicalContext\":{\"visibleContext\":";
    if (!json || strlen(json) > 2048 || strncmp(json, prefix, sizeof(prefix) - 1)) {
        return false;
    }
    const char *p = json + sizeof(prefix) - 1;
    const bool negative = *p == '-';
    p += negative ? 1 : 0;
    uint64_t value;
    if (!number(p, value) || value > 2147483647u || (*p != ',' && *p != '}')) {
        return false;
    }
    context = negative ? -static_cast<int>(value) : static_cast<int>(value);
    return true;
}
bool phoneContextSafe(const char *json) {
    // Any screen of iDrive's but a camera view: 1023 (F-series NBTevo_Y24073J)
    // and 692 (Supra Top View) are cameras (docs/bridge-design.md), reverse
    // and park assist are phoneParking's. Not GFXIDENTIFIER_INVALID: every
    // screen without a focused widget reports it (car 0.15.0: screen 1171,
    // Media/Radio). The opening itself is iDrive's own (back to the entry's
    // list, then the entry), and the manager covers iDrive only once iDrive
    // holds on its blank state.
    int context = 0;
    return phoneContextRead(json, context) && context >= 0 && context != 692 && context != 1023 &&
           !strstr(json, "Camera") && !strstr(json, "camera");
}

} // namespace gui
} // namespace nbt
