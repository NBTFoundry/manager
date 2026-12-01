// SPDX-License-Identifier: MPL-2.0
// The `most` bridge records (include/nbt/most_wire.h): the C functions alone,
// with no dependency beyond the C library, so that the SDK (and an
// application) compiles this file unchanged (the SDK's READERS).
#include "nbt/most_wire.h"

#include <string.h>

namespace {

uint16_t get16(const uint8_t *p) {
    return static_cast<uint16_t>(p[0] | (static_cast<uint16_t>(p[1]) << 8));
}

uint32_t get32(const uint8_t *p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

void put16(uint8_t *p, uint16_t v) {
    p[0] = static_cast<uint8_t>(v);
    p[1] = static_cast<uint8_t>(v >> 8);
}

void put32(uint8_t *p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v);
    p[1] = static_cast<uint8_t>(v >> 8);
    p[2] = static_cast<uint8_t>(v >> 16);
    p[3] = static_cast<uint8_t>(v >> 24);
}

void writePrefix(uint8_t *out, uint8_t recordType) {
    out[0] = NBT_MOST_WIRE_VERSION;
    out[1] = recordType;
    out[2] = 0;
    out[3] = 0;
}

int sized(bool validSize, int kind) {
    return validSize ? kind : -1;
}

} // namespace

int nbt_most_wire_type(const uint8_t *record, size_t length) {
    if (!record || length < 4 || record[0] != NBT_MOST_WIRE_VERSION) {
        return -1;
    }
    switch (record[1]) {
    case NBT_MOST_WIRE_STATE:
        return sized(length == 12, NBT_MOST_WIRE_STATE);
    case NBT_MOST_WIRE_RESULT:
        return sized(length == 12, NBT_MOST_WIRE_RESULT);
    case NBT_MOST_WIRE_REGISTRY:
        return sized(length >= 8, NBT_MOST_WIRE_REGISTRY);
    case NBT_MOST_WIRE_MESSAGE:
        return sized(length >= NBT_MOST_WIRE_HEADER, NBT_MOST_WIRE_MESSAGE);
    case NBT_MOST_WIRE_SEND:
        return sized(length >= NBT_MOST_WIRE_HEADER, NBT_MOST_WIRE_SEND);
    default:
        return -1;
    }
}

int nbt_most_wire_decode_state(const uint8_t *r, size_t length, nbt_most_wire_state *out) {
    if (!out || nbt_most_wire_type(r, length) != NBT_MOST_WIRE_STATE || r[4] > NBT_MOST_LINK_UP) {
        return -1;
    }
    out->link = r[4];
    out->address = get16(r + 6);
    out->dropped = get32(r + 8);
    return 0;
}

long nbt_most_wire_decode_registry(const uint8_t *r, size_t length, nbt_most_wire_entry *entries,
                                   size_t max) {
    if ((max && !entries) || nbt_most_wire_type(r, length) != NBT_MOST_WIRE_REGISTRY) {
        return -1;
    }
    const uint32_t count = get32(r + 4);
    if (count > NBT_MOST_WIRE_REGISTRY_MAX || length != 8 + 4 * static_cast<size_t>(count)) {
        return -1;
    }
    for (size_t i = 0; i < count && i < max; ++i) {
        entries[i].address = get16(r + 8 + 4 * i);
        entries[i].key = get16(r + 10 + 4 * i);
    }
    return static_cast<long>(count);
}

int nbt_most_wire_decode_message(const uint8_t *r, size_t length, nbt_most_wire_message *out) {
    const int kind = nbt_most_wire_type(r, length);
    if (!out || (kind != NBT_MOST_WIRE_MESSAGE && kind != NBT_MOST_WIRE_SEND)) {
        return -1;
    }
    const size_t n = get16(r + 20);
    if (n > NBT_MOST_WIRE_DATA_MAX || length != NBT_MOST_WIRE_HEADER + n || r[3] > 15 ||
        get16(r + 10) > 0xfff || get16(r + 22) != 0) {
        return -1;
    }
    if (kind == NBT_MOST_WIRE_SEND && (r[2] != 0 || get16(r + 4) != 0)) {
        return -1;
    }
    memset(out, 0, sizeof(*out));
    out->op = r[3];
    out->fblock = r[8];
    out->inst = r[9];
    out->fkt = get16(r + 10);
    out->tag = get32(r + 12);
    out->length = n;
    out->data = r + NBT_MOST_WIRE_HEADER;
    out->dst = get16(r + 6);
    if (kind == NBT_MOST_WIRE_MESSAGE) {
        out->flags = r[2];
        out->src = get16(r + 4);
        out->dropped = get32(r + 16);
    } else {
        out->request = get32(r + 16);
    }
    return 0;
}

int nbt_most_wire_decode_result(const uint8_t *r, size_t length, nbt_most_wire_result *out) {
    if (!out || nbt_most_wire_type(r, length) != NBT_MOST_WIRE_RESULT || r[8] > NBT_MOST_BUSY) {
        return -1;
    }
    out->request = get32(r + 4);
    out->code = r[8];
    return 0;
}

long nbt_most_wire_encode_state(const nbt_most_wire_state *s, uint8_t *out, size_t size) {
    if (!s || !out || size < 12 || s->link > NBT_MOST_LINK_UP) {
        return -1;
    }
    memset(out, 0, 12);
    writePrefix(out, NBT_MOST_WIRE_STATE);
    out[4] = s->link;
    put16(out + 6, s->address);
    put32(out + 8, s->dropped);
    return 12;
}

long nbt_most_wire_encode_registry(const nbt_most_wire_entry *e, size_t count, uint8_t *out,
                                   size_t size) {
    if ((count && !e) || !out || count > NBT_MOST_WIRE_REGISTRY_MAX || size < 8 + 4 * count) {
        return -1;
    }
    writePrefix(out, NBT_MOST_WIRE_REGISTRY);
    put32(out + 4, static_cast<uint32_t>(count));
    for (size_t i = 0; i < count; ++i) {
        put16(out + 8 + 4 * i, e[i].address);
        put16(out + 10 + 4 * i, e[i].key);
    }
    return static_cast<long>(8 + 4 * count);
}

long nbt_most_wire_encode_message(int type, const nbt_most_wire_message *m, uint8_t *out,
                                  size_t size) {
    if (!m || !out || (type != NBT_MOST_WIRE_MESSAGE && type != NBT_MOST_WIRE_SEND) ||
        m->length > NBT_MOST_WIRE_DATA_MAX || (m->length && !m->data) || m->op > 15 ||
        m->fkt > 0xfff || size < NBT_MOST_WIRE_HEADER + m->length) {
        return -1;
    }
    memset(out, 0, NBT_MOST_WIRE_HEADER);
    writePrefix(out, static_cast<uint8_t>(type));
    out[3] = m->op;
    out[8] = m->fblock;
    out[9] = m->inst;
    put16(out + 10, m->fkt);
    put32(out + 12, m->tag);
    put16(out + 20, static_cast<uint16_t>(m->length));
    put16(out + 6, m->dst);
    if (type == NBT_MOST_WIRE_MESSAGE) {
        out[2] = m->flags;
        put16(out + 4, m->src);
        put32(out + 16, m->dropped);
    } else {
        put32(out + 16, m->request);
    }
    if (m->length) {
        memcpy(out + NBT_MOST_WIRE_HEADER, m->data, m->length);
    }
    return static_cast<long>(NBT_MOST_WIRE_HEADER + m->length);
}

long nbt_most_wire_encode_result(const nbt_most_wire_result *r, uint8_t *out, size_t size) {
    if (!r || !out || size < 12 || r->code > NBT_MOST_BUSY) {
        return -1;
    }
    memset(out, 0, 12);
    writePrefix(out, NBT_MOST_WIRE_RESULT);
    put32(out + 4, r->request);
    out[8] = r->code;
    return 12;
}
