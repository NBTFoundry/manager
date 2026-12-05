// SPDX-License-Identifier: MPL-2.0
// Bridge capability `capture`'s datagrams (include/nbt/capture_wire.h). The
// NBT App SDK carries a verbatim copy of this reader.
#include "nbt/capture_wire.h"

namespace {

bool valid(uint8_t kind, uint8_t argument) {
    switch (kind) {
    case NBT_CAPTURE_COPY:
        return !argument;
    case NBT_CAPTURE_BAR:
        return argument <= 1;
    case NBT_CAPTURE_COPIED:
    case NBT_CAPTURE_BAR_SET:
        return argument <= NBT_CAPTURE_MALFORMED;
    default:
        return false;
    }
}

} // namespace

int nbt_capture_band_rows(int height) {
    if (height < 3) {
        return height > 0 ? 1 : 0;
    }
    const int rows = (64 * height + 270) / 540;
    return rows < 1 ? 1 : rows >= height ? height - 1 : rows;
}

int nbt_capture_wire_encode(uint8_t kind, uint8_t argument, uint8_t *out, size_t capacity) {
    if (!out || capacity < NBT_CAPTURE_WIRE_SIZE || !valid(kind, argument)) {
        return -1;
    }
    out[0] = NBT_CAPTURE_WIRE_VERSION;
    out[1] = kind;
    out[2] = argument;
    out[3] = 0;
    return static_cast<int>(NBT_CAPTURE_WIRE_SIZE);
}

int nbt_capture_wire_decode(const uint8_t *data, size_t size, nbt_capture_datagram *out) {
    if (!data || !out || size != NBT_CAPTURE_WIRE_SIZE || data[0] != NBT_CAPTURE_WIRE_VERSION ||
        data[3] || !valid(data[1], data[2])) {
        return -1;
    }
    out->kind = data[1];
    out->argument = data[2];
    return 0;
}
