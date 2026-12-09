// SPDX-License-Identifier: MPL-2.0
#include "nbt/gamepad/shared_state.hpp"
#include "nbt/capture/control.h"
#include <errno.h>
#include <string.h>
#include <unistd.h>
namespace nbt {
namespace gamepad {
namespace {
const uint8_t kMagic[4] = {'N', 'G', 'P', 'S'};
void put(uint8_t *p, uint64_t v, unsigned n) {
    for (unsigned i = 0; i < n; ++i) {
        p[i] = static_cast<uint8_t>(v >> (8 * i));
    }
}
uint64_t get(const uint8_t *p, unsigned n) {
    uint64_t v = 0;
    for (unsigned i = 0; i < n; ++i) {
        v |= static_cast<uint64_t>(p[i]) << (8 * i);
    }
    return v;
}
nbt_gamepad_wire_state disconnected() {
    nbt_gamepad_wire_state s;
    memset(&s, 0, sizeof(s));
    return s;
}
} // namespace
void encodeRecord(const nbt_gamepad_wire_state &state, uint32_t count, uint64_t now,
                  uint8_t out[kStateRecordSize]) {
    memset(out, 0, kStateRecordSize);
    memcpy(out, kMagic, sizeof(kMagic));
    put(out + 4, count, 4);
    put(out + 8, now, 8);
    // The family goes in byte 44, the wire state's byte 3 stays 0: hosts of
    // the previous release read the record and reject a family there.
    nbt_gamepad_wire_state wire = state;
    wire.family = 0;
    if (state.family > NBT_GAMEPAD_FAMILY_MAX || (state.family && !state.connected) ||
        nbt_gamepad_wire_encode(&wire, out + 16, NBT_GAMEPAD_WIRE_SIZE) < 0) {
        memset(out, 0, kStateRecordSize); // an invalid state is published as none
        return;
    }
    put(out + 40, count, 4);
    out[44] = state.family;
}
nbt_gamepad_wire_state decodeRecord(const uint8_t *p, size_t size, uint64_t now) {
    nbt_gamepad_wire_state s;
    if (!p || size != kStateRecordSize || memcmp(p, kMagic, sizeof(kMagic)) ||
        get(p + 4, 4) != get(p + 40, 4) ||
        nbt_gamepad_wire_decode(p + 16, NBT_GAMEPAD_WIRE_SIZE, &s) || s.family ||
        p[44] > NBT_GAMEPAD_FAMILY_MAX || (p[44] && !s.connected) || p[45] || p[46] || p[47]) {
        return disconnected();
    }
    s.family = p[44];
    const uint64_t stamp = get(p + 8, 8);
    if (now < stamp || now - stamp > kStateStaleMs) {
        return disconnected(); // the GUI stopped publishing
    }
    return s;
}
StateWriter::StateWriter() : fd_(), count_() {
}
bool StateWriter::open(const char *path) {
    fd_.reset(path ? nbt_capture_open_shmem_checked(path, 1) : -1);
    return fd_.valid();
}
void StateWriter::publish(const nbt_gamepad_wire_state &state, uint64_t now) {
    if (!fd_.valid()) {
        return;
    }
    const unsigned pad = state.pad < NBT_GAMEPAD_PADS ? state.pad : 0;
    uint8_t record[kStateRecordSize];
    encodeRecord(state, ++count_[pad], now, record);
    ssize_t n;
    do {
        n = pwrite(fd_.get(), record, sizeof(record), static_cast<off_t>(pad * kStateRecordSize));
    } while (n < 0 && errno == EINTR);
}
StateReader::StateReader() : fd_(), retryAt_(0) {
}
nbt_gamepad_wire_state StateReader::read(const char *path, unsigned pad, uint64_t now) {
    if (!fd_.valid() && path && now >= retryAt_) {
        retryAt_ = now + 1000;
        fd_.reset(nbt_capture_open_shmem_checked(path, 0));
    }
    nbt_gamepad_wire_state none = disconnected();
    none.pad = static_cast<uint8_t>(pad);
    if (!fd_.valid() || pad >= NBT_GAMEPAD_PADS) {
        return none;
    }
    const off_t at = static_cast<off_t>(pad * kStateRecordSize);
    uint8_t record[kStateRecordSize];
    // The GUI rewrites the record up to every 5 ms: a read that met a write
    // (its two counts differ) is read again, not taken as an unplugged pad.
    for (unsigned attempt = 0;; ++attempt) {
        ssize_t n;
        do {
            n = pread(fd_.get(), record, sizeof(record), at);
        } while (n < 0 && errno == EINTR);
        if (n < 0) {
            fd_.reset(); // opened again within a second
            return none;
        }
        if (attempt < 2 && static_cast<size_t>(n) == sizeof(record) &&
            get(record + 4, 4) != get(record + 40, 4)) {
            continue;
        }
        const nbt_gamepad_wire_state s = decodeRecord(record, static_cast<size_t>(n), now);
        return s.pad == pad ? s : none; // a record in the wrong place counts as none
    }
}
} // namespace gamepad
} // namespace nbt
