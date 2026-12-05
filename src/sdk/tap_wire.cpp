// SPDX-License-Identifier: MPL-2.0
// Bridge capability `tap`'s datagrams (include/nbt/tap_wire.h). The NBT App
// SDK carries a verbatim copy of this reader.
#include "nbt/tap_wire.h"

#include <string.h>

int nbt_tap_wire_encode(uint8_t kind, uint8_t rule, uint8_t argument, const uint8_t source[4],
                        uint16_t port, const uint8_t *body, size_t size, uint8_t *out,
                        size_t capacity) {
    if (!out || rule >= NBT_TAP_RULES || capacity < NBT_TAP_WIRE_HEADER) {
        return -1;
    }
    out[0] = NBT_TAP_WIRE_VERSION;
    out[1] = kind;
    out[2] = rule;
    out[3] = argument;
    if (kind == NBT_TAP_STATE) {
        return argument <= NBT_TAP_ON && !size ? static_cast<int>(NBT_TAP_WIRE_HEADER) : -1;
    }
    if (kind == NBT_TAP_FRAME) {
        if (argument || source || port || !body || size < 14 || size > NBT_TAP_WIRE_FRAME_MAX ||
            capacity - NBT_TAP_WIRE_HEADER < size) {
            return -1;
        }
        memcpy(out + 4, body, size);
        return static_cast<int>(NBT_TAP_WIRE_HEADER + size);
    }
    if (kind != NBT_TAP_DATAGRAM || argument || !source || (size && !body) ||
        size > NBT_TAP_WIRE_BODY_MAX || capacity - NBT_TAP_WIRE_HEADER < 6u + size) {
        return -1;
    }
    memcpy(out + 4, source, 4);
    out[8] = static_cast<uint8_t>(port >> 8);
    out[9] = static_cast<uint8_t>(port);
    if (size) {
        memcpy(out + 10, body, size);
    }
    return static_cast<int>(NBT_TAP_WIRE_HEADER + 6u + size);
}

int nbt_tap_wire_decode(const uint8_t *data, size_t size, nbt_tap_datagram *out) {
    if (!data || !out || size < NBT_TAP_WIRE_HEADER || size > NBT_TAP_WIRE_MAX ||
        data[0] != NBT_TAP_WIRE_VERSION || data[2] >= NBT_TAP_RULES) {
        return -1;
    }
    memset(out, 0, sizeof(*out));
    out->kind = data[1];
    out->rule = data[2];
    out->argument = data[3];
    if (data[1] == NBT_TAP_STATE) {
        return size == NBT_TAP_WIRE_HEADER && data[3] <= NBT_TAP_ON ? 0 : -1;
    }
    if (data[1] == NBT_TAP_FRAME) {
        if (data[3] || size < NBT_TAP_WIRE_HEADER + 14u) {
            return -1;
        }
        out->body = data + 4;
        out->size = size - 4;
        return 0;
    }
    if (data[1] != NBT_TAP_DATAGRAM || data[3] || size < NBT_TAP_WIRE_HEADER + 6u ||
        size > NBT_TAP_WIRE_HEADER + 6u + NBT_TAP_WIRE_BODY_MAX) {
        return -1;
    }
    memcpy(out->source, data + 4, 4);
    out->port = static_cast<uint16_t>((data[8] << 8) | data[9]);
    out->body = data + 10;
    out->size = size - 10;
    return 0;
}
