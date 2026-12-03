// SPDX-License-Identifier: MPL-2.0
// Capability `accessory`'s frames (nbt/accessory_wire.h). Copied verbatim into
// the SDK.
#include "nbt/accessory_wire.h"

#include <string.h>

namespace {

enum Takes { kNoBody = 0, kBody = 1, kAnyBody = 2 };

struct Kind {
    uint8_t kind;
    bool link;
    Takes body;
};

const Kind kKinds[] = {
    {NBT_ACCESSORY_HELLO, false, kBody},   {NBT_ACCESSORY_SWITCH, false, kNoBody},
    {NBT_ACCESSORY_OPEN, true, kBody},     {NBT_ACCESSORY_RECEIVE, true, kNoBody},
    {NBT_ACCESSORY_WRITE, true, kAnyBody}, {NBT_ACCESSORY_ABORT, true, kNoBody},
    {NBT_ACCESSORY_CLOSE, true, kNoBody},  {NBT_ACCESSORY_RESET, false, kBody},
    {NBT_ACCESSORY_READY, false, kBody},   {NBT_ACCESSORY_SWITCHED, false, kNoBody},
    {NBT_ACCESSORY_OPENED, true, kNoBody}, {NBT_ACCESSORY_WRITTEN, true, kNoBody},
    {NBT_ACCESSORY_CLOSED, true, kNoBody}, {NBT_ACCESSORY_RESET_DONE, false, kBody},
    {NBT_ACCESSORY_PLUGGED, false, kBody}, {NBT_ACCESSORY_UNPLUGGED, false, kBody},
    {NBT_ACCESSORY_DATA, true, kAnyBody},  {NBT_ACCESSORY_ENDED, true, kAnyBody},
};

const Kind *find(uint8_t kind) {
    for (size_t i = 0; i < sizeof(kKinds) / sizeof(kKinds[0]); ++i) {
        if (kKinds[i].kind == kind) {
            return &kKinds[i];
        }
    }
    return NULL;
}

void put32(uint8_t *out, uint32_t value) {
    out[0] = static_cast<uint8_t>(value >> 24);
    out[1] = static_cast<uint8_t>(value >> 16);
    out[2] = static_cast<uint8_t>(value >> 8);
    out[3] = static_cast<uint8_t>(value);
}

uint32_t get32(const uint8_t *in) {
    return static_cast<uint32_t>(in[0]) << 24 | static_cast<uint32_t>(in[1]) << 16 |
           static_cast<uint32_t>(in[2]) << 8 | in[3];
}

} // namespace

extern "C" int nbt_accessory_wire_encode(uint8_t kind, uint8_t link, uint8_t argument,
                                         uint32_t value, const uint8_t *body, size_t size,
                                         uint8_t *out, size_t capacity) {
    if (!out || size > NBT_ACCESSORY_BODY_MAX || (size && !body) ||
        capacity < 4 + NBT_ACCESSORY_HEADER + size) {
        return -1;
    }
    put32(out, static_cast<uint32_t>(NBT_ACCESSORY_HEADER + size));
    out[4] = NBT_ACCESSORY_WIRE_VERSION;
    out[5] = kind;
    out[6] = link;
    out[7] = argument;
    put32(out + 8, value);
    if (size) {
        memcpy(out + 4 + NBT_ACCESSORY_HEADER, body, size);
    }
    return static_cast<int>(4 + NBT_ACCESSORY_HEADER + size);
}

extern "C" long nbt_accessory_wire_size(const uint8_t head[4]) {
    const uint32_t size = head ? get32(head) : 0;
    return size < NBT_ACCESSORY_HEADER || size > NBT_ACCESSORY_HEADER + NBT_ACCESSORY_BODY_MAX
               ? -1
               : static_cast<long>(size);
}

extern "C" int nbt_accessory_wire_decode(const uint8_t *data, size_t size,
                                         nbt_accessory_frame *out) {
    if (!data || !out || size < NBT_ACCESSORY_HEADER ||
        size > NBT_ACCESSORY_HEADER + NBT_ACCESSORY_BODY_MAX ||
        data[0] != NBT_ACCESSORY_WIRE_VERSION) {
        return -1;
    }
    const Kind *kind = find(data[1]);
    const size_t body = size - NBT_ACCESSORY_HEADER;
    if (!kind || (kind->link ? data[2] >= NBT_ACCESSORY_LINKS : data[2] != NBT_ACCESSORY_NO_LINK) ||
        (kind->body == kNoBody && body) || (kind->body == kBody && !body)) {
        return -1;
    }
    out->kind = data[1];
    out->link = data[2];
    out->argument = data[3];
    out->value = get32(data + 4);
    out->body = data + NBT_ACCESSORY_HEADER;
    out->size = body;
    return 0;
}

extern "C" int nbt_accessory_identity_parse(const uint8_t *body, size_t size,
                                            const char *fields[NBT_ACCESSORY_FIELDS]) {
    size_t at = 0;
    for (unsigned i = 0; i < NBT_ACCESSORY_FIELDS; ++i) {
        const size_t start = at;
        while (at < size && body[at]) {
            if (body[at] < 0x20 || body[at] > 0x7e || at - start >= NBT_ACCESSORY_FIELD_MAX) {
                return -1;
            }
            ++at;
        }
        if (at >= size) {
            return -1; // no NUL
        }
        fields[i] = reinterpret_cast<const char *>(body + start);
        ++at;
    }
    return at == size ? 0 : -1;
}

extern "C" int nbt_accessory_key_check(const uint8_t *body, size_t size) {
    if (!body || !size || size > NBT_ACCESSORY_KEY_MAX) {
        return -1;
    }
    for (size_t i = 0; i < size; ++i) {
        const uint8_t c = body[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
              c == '.' || c == '_' || c == '-')) {
            return -1;
        }
    }
    return 0;
}
