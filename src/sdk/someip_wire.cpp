// SPDX-License-Identifier: MPL-2.0
// Copied verbatim into NBTFoundry/sdk (make check-readers there).
#include "nbt/someip_wire.h"

#include <string.h>

namespace {

uint32_t be32(const uint8_t *p) {
    return static_cast<uint32_t>(p[0]) << 24 | static_cast<uint32_t>(p[1]) << 16 |
           static_cast<uint32_t>(p[2]) << 8 | p[3];
}

uint16_t be16(const uint8_t *p) {
    return static_cast<uint16_t>(p[0] << 8 | p[1]);
}

bool unitName(const uint8_t *p, size_t n) {
    if (!n || n > NBT_SOMEIP_UNIT_NAME_MAX) {
        return false;
    }
    for (size_t i = 0; i < n; ++i) {
        if (!((p[i] >= 'a' && p[i] <= 'z') || (p[i] >= '0' && p[i] <= '9') || p[i] == '-')) {
            return false;
        }
    }
    return true;
}

bool valid(uint8_t kind, uint8_t link, uint8_t argument, const uint8_t *payload, size_t size) {
    if (link >= NBT_SOMEIP_LINKS || (size && !payload)) {
        return false;
    }
    switch (kind) {
    case NBT_SOMEIP_OPEN:
        return !argument && unitName(payload, size);
    case NBT_SOMEIP_SEND:
    case NBT_SOMEIP_RECV:
        return !argument && !nbt_someip_message_parse(payload, size, NULL);
    case NBT_SOMEIP_CLOSE:
        return !argument && !size;
    case NBT_SOMEIP_OPENED:
    case NBT_SOMEIP_CLOSED:
        return argument <= NBT_SOMEIP_FULL && (size == 0 || size == 4) &&
               (kind == NBT_SOMEIP_CLOSED || argument != NBT_SOMEIP_OK || !size);
    default:
        return false;
    }
}

} // namespace

int nbt_someip_wire_encode(uint8_t kind, uint8_t link, uint8_t argument, const uint8_t *payload,
                           size_t size, uint8_t *out, size_t capacity) {
    if (!out || !valid(kind, link, argument, payload, size) ||
        capacity < NBT_SOMEIP_WIRE_HEADER + size) {
        return -1;
    }
    out[0] = NBT_SOMEIP_WIRE_VERSION;
    out[1] = kind;
    out[2] = link;
    out[3] = argument;
    if (size) {
        memcpy(out + NBT_SOMEIP_WIRE_HEADER, payload, size);
    }
    return static_cast<int>(NBT_SOMEIP_WIRE_HEADER + size);
}

int nbt_someip_wire_decode(const uint8_t *data, size_t size, nbt_someip_datagram *out) {
    if (!data || !out || size < NBT_SOMEIP_WIRE_HEADER || size > NBT_SOMEIP_WIRE_MAX ||
        data[0] != NBT_SOMEIP_WIRE_VERSION) {
        return -1;
    }
    const uint8_t *payload = size > NBT_SOMEIP_WIRE_HEADER ? data + NBT_SOMEIP_WIRE_HEADER : NULL;
    const size_t n = size - NBT_SOMEIP_WIRE_HEADER;
    if (!valid(data[1], data[2], data[3], payload, n)) {
        return -1;
    }
    out->kind = data[1];
    out->link = data[2];
    out->argument = data[3];
    out->payload = payload;
    out->size = n;
    return 0;
}

size_t nbt_someip_message_size(const uint8_t *data, size_t size) {
    if (!data || size < 8) {
        return 0;
    }
    const uint32_t length = be32(data + 4);
    if (length < 8 || length > NBT_SOMEIP_MESSAGE_MAX - 8) {
        return 0;
    }
    return 8u + length;
}

int nbt_someip_message_parse(const uint8_t *data, size_t size, nbt_someip_header *out) {
    if (!data || size < NBT_SOMEIP_MESSAGE_HEADER || nbt_someip_message_size(data, size) != size) {
        return -1;
    }
    if (out) {
        out->service = be16(data);
        out->method = be16(data + 2);
        out->length = be32(data + 4);
        out->client = be16(data + 8);
        out->session = be16(data + 10);
        out->protocol = data[12];
        out->interface = data[13];
        out->type = data[14];
        out->code = data[15];
    }
    return 0;
}
