// SPDX-License-Identifier: MPL-2.0
#include "nbt/diag/standstill.hpp"

#include "nbt/bridge_hold.h"
#include "nbt/gui/car_data_relay.hpp"
#include "nbt/gui/phone_wake.hpp"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

namespace nbt {
namespace diag {
namespace {

// One byte more than a line may hold: a longer file is no line.
const size_t kReadMax = NBT_CDS_LINE_MAX + 1;

int readOnce(const char *path, char *out) {
    const int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        return -1;
    }
    ssize_t n;
    do {
        n = ::read(fd, out, kReadMax);
    } while (n < 0 && errno == EINTR);
    close(fd);
    return n < 0 ? -1 : static_cast<int>(n);
}

// Printable ASCII as it is, a newline as \n, any other byte as \xHH.
void escape(const char *line, int size, char *out, size_t room) {
    size_t at = 0;
    for (int i = 0; i < size && at + 5 < room; ++i) {
        const unsigned char c = static_cast<unsigned char>(line[i]);
        const int n = c == '\n'             ? snprintf(out + at, room - at, "\\n")
                      : c >= 32 && c <= 126 ? snprintf(out + at, room - at, "%c", c)
                                            : snprintf(out + at, room - at, "\\x%02x", c);
        at += n > 0 ? static_cast<size_t>(n) : 0;
    }
    out[at] = 0;
}

} // namespace

const uint64_t Standstill::kFreshMs;
const uint64_t Standstill::kReadMs;

Standstill::Standstill()
    : path_(), last_(), sequence_(0), zeroMs_(0), readMs_(0), sequenced_(false), zero_(false),
      wasRead_(false) {
    snprintf(last_, sizeof(last_), "not read");
}

bool Standstill::watch(const char *carDataDir) {
    *this = Standstill();
    if (!carDataDir ||
        gui::carDataValuePath(carDataDir, "driving.speedActual", path_, sizeof(path_))) {
        path_[0] = 0; // read() then finds no file
        return false;
    }
    return true;
}

void Standstill::poll(uint64_t nowMs) {
    if (!wasRead_ || nowMs < readMs_ || nowMs - readMs_ >= kReadMs) {
        read(nowMs);
    }
}

void Standstill::read(uint64_t nowMs) {
    char first[kReadMax], second[kReadMax];
    readMs_ = nowMs;
    wasRead_ = true;
    const int n = path_[0] ? readOnce(path_, first) : -1;
    if (n > 0 && (readOnce(path_, second) != n || memcmp(first, second, static_cast<size_t>(n)))) {
        snprintf(last_, sizeof(last_), "changing");
        return;
    }
    sample(first, n, nowMs);
}

void Standstill::sample(const char *line, int size, uint64_t nowMs) {
    if (!line || size < 0) {
        snprintf(last_, sizeof(last_), "no file");
        return;
    }
    escape(line, size, last_, sizeof(last_));
    uint64_t sequence = 0;
    char value[NBT_CDS_VALUE_MAX + 1];
    if (nbt_cds_value_parse(line, static_cast<size_t>(size), &sequence, value)) {
        return; // not a whole line: nothing new
    }
    const bool fresh = sequenced_ && sequence != sequence_;
    sequenced_ = true;
    sequence_ = sequence;
    unsigned speed = 1;
    if (!gui::phoneSpeed(value, speed)) {
        return; // no speed: nothing new
    }
    if (speed) {
        zero_ = false; // moving, written now or before
    } else if (fresh) {
        zero_ = true;
        zeroMs_ = nowMs;
    }
}

bool Standstill::still(uint64_t nowMs) const {
    return zero_ && nowMs >= zeroMs_ && nowMs - zeroMs_ <= kFreshMs;
}

void Standstill::describe(uint64_t nowMs, char *out, size_t size) const {
    if (!out || !size) {
        return;
    }
    if (zero_ && nowMs >= zeroMs_) {
        snprintf(out, size, "speed \"%s\", its last new 0 %llu ms ago", last_,
                 static_cast<unsigned long long>(nowMs - zeroMs_));
    } else {
        snprintf(out, size, "speed \"%s\", no new 0 since a speed or the start", last_);
    }
}

} // namespace diag
} // namespace nbt
