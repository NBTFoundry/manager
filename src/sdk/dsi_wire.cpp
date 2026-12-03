// SPDX-License-Identifier: MPL-2.0
// Copied verbatim into NBTFoundry/sdk (make check-readers there).
#include "nbt/dsi_wire.h"

#include <string.h>

namespace {

uint32_t be32(const uint8_t *p) {
    return static_cast<uint32_t>(p[0]) << 24 | static_cast<uint32_t>(p[1]) << 16 |
           static_cast<uint32_t>(p[2]) << 8 | p[3];
}

void put32(uint8_t *p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v >> 24);
    p[1] = static_cast<uint8_t>(v >> 16);
    p[2] = static_cast<uint8_t>(v >> 8);
    p[3] = static_cast<uint8_t>(v);
}

/* `<role>.<interface>`: letters, digits and `_`, one dot between two parts. */
bool serviceName(const uint8_t *p, size_t n) {
    size_t dots = 0, part = 0;
    if (!p || !n || n > NBT_DSI_WIRE_NAME_MAX) {
        return false;
    }
    for (size_t i = 0; i < n; ++i) {
        const uint8_t c = p[i];
        if (c == '.') {
            if (!part || ++dots > 1) {
                return false;
            }
            part = 0;
        } else if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                   c == '_') {
            ++part;
        } else {
            return false;
        }
    }
    return dots == 1 && part;
}

/* Header bytes before the body: 4 for an id, 12 for DATA. */
size_t fixedBytes(uint8_t kind) {
    switch (kind) {
    case NBT_DSI_REQUEST:
    case NBT_DSI_NOTIFY:
        return 4;
    case NBT_DSI_DATA:
        return 12;
    default:
        return 0;
    }
}

bool valid(uint8_t kind, uint8_t client, uint8_t argument, const uint8_t *body, size_t size,
           bool withId) {
    if (client >= NBT_DSI_CLIENTS || (size && !body) || size > NBT_DSI_WIRE_BODY_MAX) {
        return false;
    }
    switch (kind) {
    case NBT_DSI_OPEN:
        return !argument && serviceName(body, size);
    case NBT_DSI_REQUEST:
    case NBT_DSI_DATA:
        return !argument;
    case NBT_DSI_NOTIFY:
        return !argument && !size;
    case NBT_DSI_CLOSE:
    case NBT_DSI_ATTACHED:
    case NBT_DSI_DETACHED:
        return !argument && !size && !withId;
    case NBT_DSI_OPENED:
        return argument <= NBT_DSI_NOT_OPEN && argument != NBT_DSI_NO_REQUEST &&
               argument != NBT_DSI_NO_NOTIFY && !size && !withId;
    case NBT_DSI_REFUSED:
        return argument && argument <= NBT_DSI_NOT_OPEN && !size;
    default:
        return false;
    }
}

} // namespace

int nbt_dsi_wire_encode(uint8_t kind, uint8_t client, uint8_t argument, uint32_t id, uint32_t type,
                        uint32_t sequence, const uint8_t *body, size_t size, uint8_t *out,
                        size_t capacity) {
    // REFUSED carries its id unless it answers a malformed datagram.
    const size_t fixed =
        kind == NBT_DSI_REFUSED && argument != NBT_DSI_MALFORMED ? 4 : fixedBytes(kind);
    if (!out || !valid(kind, client, argument, body, size, fixed != 0) ||
        capacity < NBT_DSI_WIRE_HEADER + fixed + size) {
        return -1;
    }
    out[0] = NBT_DSI_WIRE_VERSION;
    out[1] = kind;
    out[2] = client;
    out[3] = argument;
    uint8_t *p = out + NBT_DSI_WIRE_HEADER;
    if (kind == NBT_DSI_DATA) {
        put32(p, type);
        put32(p + 4, id);
        put32(p + 8, sequence);
    } else if (fixed) {
        put32(p, id);
    }
    if (size) {
        memcpy(p + fixed, body, size);
    }
    return static_cast<int>(NBT_DSI_WIRE_HEADER + fixed + size);
}

int nbt_dsi_wire_decode(const uint8_t *data, size_t size, nbt_dsi_datagram *out) {
    if (!data || !out || size < NBT_DSI_WIRE_HEADER || size > NBT_DSI_WIRE_MAX ||
        data[0] != NBT_DSI_WIRE_VERSION) {
        return -1;
    }
    const uint8_t kind = data[1];
    size_t fixed = fixedBytes(kind);
    size_t n = size - NBT_DSI_WIRE_HEADER;
    if (kind == NBT_DSI_REFUSED) {
        fixed = n == 4 ? 4 : 0;
        if (n != fixed || (!fixed && data[3] != NBT_DSI_MALFORMED)) {
            return -1;
        }
    }
    if (n < fixed) {
        return -1;
    }
    const uint8_t *p = data + NBT_DSI_WIRE_HEADER;
    n -= fixed;
    if (!valid(kind, data[2], data[3], n ? p + fixed : NULL, n, fixed != 0)) {
        return -1;
    }
    memset(out, 0, sizeof(*out));
    out->kind = kind;
    out->client = data[2];
    out->argument = data[3];
    if (kind == NBT_DSI_DATA) {
        out->type = be32(p);
        out->id = be32(p + 4);
        out->sequence = be32(p + 8);
    } else if (fixed) {
        out->id = be32(p);
    }
    out->body = n ? p + fixed : NULL;
    out->size = n;
    return 0;
}
