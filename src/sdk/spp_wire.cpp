// SPDX-License-Identifier: MPL-2.0
// Bridge capability `spp`'s datagrams (include/nbt/spp_wire.h). The NBT App
// SDK carries a verbatim copy of this reader.
#include "nbt/spp_wire.h"

namespace {

bool valid(uint8_t kind, uint8_t node, uint8_t argument) {
    switch (kind) {
    case NBT_SPP_LIST:
        return !node && !argument;
    case NBT_SPP_OPEN:
        return node < NBT_SPP_NODES && !argument;
    case NBT_SPP_NODES_KIND:
        return !node;
    case NBT_SPP_OPENED:
        return node < NBT_SPP_NODES && argument <= NBT_SPP_MALFORMED;
    default:
        return false;
    }
}

} // namespace

int nbt_spp_wire_encode(uint8_t kind, uint8_t node, uint8_t argument, uint8_t *out,
                        size_t capacity) {
    if (!out || capacity < NBT_SPP_WIRE_SIZE || !valid(kind, node, argument)) {
        return -1;
    }
    out[0] = NBT_SPP_WIRE_VERSION;
    out[1] = kind;
    out[2] = node;
    out[3] = argument;
    return static_cast<int>(NBT_SPP_WIRE_SIZE);
}

int nbt_spp_wire_decode(const uint8_t *data, size_t size, nbt_spp_datagram *out) {
    if (!data || !out || size != NBT_SPP_WIRE_SIZE || data[0] != NBT_SPP_WIRE_VERSION ||
        !valid(data[1], data[2], data[3])) {
        return -1;
    }
    out->kind = data[1];
    out->node = data[2];
    out->argument = data[3];
    return 0;
}
