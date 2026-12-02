// SPDX-License-Identifier: MPL-2.0
#include "nbt/mic_wire.h"
#include <string.h>
namespace {
const uint8_t kRequest = 0x6d; // 'm'
const uint8_t kData = 0x4d;    // 'M'
const uint8_t kVersion = 1;
uint32_t get32(const uint8_t *p) {
    return static_cast<uint32_t>(p[0]) | static_cast<uint32_t>(p[1]) << 8 |
           static_cast<uint32_t>(p[2]) << 16 | static_cast<uint32_t>(p[3]) << 24;
}
uint16_t get16(const uint8_t *p) {
    return static_cast<uint16_t>(p[0] | p[1] << 8);
}
bool valid(const nbt_mic_wire_header &h) {
    return h.on <= 1 && h.samples <= NBT_MIC_WIRE_SAMPLES_MAX &&
           (h.on ? h.rate >= 8000 && h.reason == 0
                 : !h.rate && !h.samples && h.reason <= NBT_MIC_OFF_UNAVAILABLE);
}
} // namespace
int nbt_mic_wire_request_encode(int on, uint8_t *p, size_t n) {
    if (!p || n < NBT_MIC_WIRE_REQUEST_SIZE || (on != 0 && on != 1)) {
        return -1;
    }
    p[0] = kRequest;
    p[1] = kVersion;
    p[2] = static_cast<uint8_t>(on);
    p[3] = 0;
    return NBT_MIC_WIRE_REQUEST_SIZE;
}
int nbt_mic_wire_request_decode(const uint8_t *p, size_t n, int *on) {
    if (!p || !on || n != NBT_MIC_WIRE_REQUEST_SIZE || p[0] != kRequest || p[1] != kVersion ||
        p[2] > 1 || p[3]) {
        return -1;
    }
    *on = p[2];
    return 0;
}
int nbt_mic_wire_encode(const nbt_mic_wire_header *h, uint8_t *p, size_t n) {
    if (!h || !p || n < NBT_MIC_WIRE_HEADER_SIZE || !valid(*h)) {
        return -1;
    }
    p[0] = kData;
    p[1] = kVersion;
    p[2] = h->on;
    p[3] = h->reason;
    p[4] = static_cast<uint8_t>(h->rate);
    p[5] = static_cast<uint8_t>(h->rate >> 8);
    p[6] = static_cast<uint8_t>(h->samples);
    p[7] = static_cast<uint8_t>(h->samples >> 8);
    for (unsigned i = 0; i < 4; ++i) {
        p[8 + i] = static_cast<uint8_t>(h->sequence >> (8 * i));
    }
    return NBT_MIC_WIRE_HEADER_SIZE;
}
int nbt_mic_wire_decode(const uint8_t *p, size_t n, nbt_mic_wire_header *out) {
    if (!p || !out || n < NBT_MIC_WIRE_HEADER_SIZE || p[0] != kData || p[1] != kVersion) {
        return -1;
    }
    nbt_mic_wire_header h;
    memset(&h, 0, sizeof(h));
    h.on = p[2];
    h.reason = p[3];
    h.rate = get16(p + 4);
    h.samples = get16(p + 6);
    h.sequence = get32(p + 8);
    if (!valid(h) || n != NBT_MIC_WIRE_HEADER_SIZE + 2u * h.samples) {
        return -1;
    }
    *out = h;
    return 0;
}
