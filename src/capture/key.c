// SPDX-License-Identifier: MPL-2.0
/* A controller key for iDrive in a real message's envelope (nbt/capture/key.h). */
#include "nbt/capture/key.h"

#include <string.h>

#define DSI_HEADER_BYTES 16u
#define DSI_INFO_PROCESS_MSG 0x80000001u
#define KEY_FBLOCK 0xE5u
#define KEY_SLOTS 7u

static uint32_t le32(const unsigned char *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

int nbt_capture_key_learn(nbt_capture_key_template *t, const unsigned char *bytes, size_t length) {
    const unsigned char *m;
    uint32_t tx_type, variant_value;
    unsigned fkt;
    uint8_t kind;
    if (!t || !bytes || length < NBT_CAPTURE_KEY_ENVELOPE ||
        le32(bytes + 8u) != DSI_INFO_PROCESS_MSG) {
        return 0;
    }
    m = bytes + DSI_HEADER_BYTES;
    tx_type = le32(m);
    variant_value = le32(m + 8u);
    /* A whole status message, as nbt_capture_classify_bytes reads one. */
    if (le32(m + 4u) != 2u || le32(m + 28u) > length - NBT_CAPTURE_KEY_ENVELOPE ||
        (tx_type == 1u && variant_value >= 19u && variant_value <= 21u) ||
        (variant_value >= 4u && variant_value <= 9u) || m[20] != 0x0Cu) {
        return 0;
    }
    fkt = (unsigned)m[18] | (unsigned)m[19] << 8;
    kind = m[16] == KEY_FBLOCK && (fkt == 0x0C46u || fkt == 0x0C47u || fkt == 0x0C4Fu)
               ? (uint8_t)NBT_CAPTURE_KEY_CONTROLLER
               : (uint8_t)NBT_CAPTURE_KEY_OTHER;
    if (kind < t->kind) {
        return 0;
    }
    memcpy(t->envelope, bytes, NBT_CAPTURE_KEY_ENVELOPE);
    t->kind = kind;
    return 1;
}

size_t nbt_capture_key_message(const nbt_capture_key_template *t, unsigned instance, unsigned fkt,
                               unsigned slot, int down, unsigned char *out, size_t size) {
    const size_t n = fkt == 0x0C47u ? 7u : fkt == 0x0C4Fu ? 8u : 0u;
    unsigned char *m;
    if (!t || t->kind == NBT_CAPTURE_KEY_NONE || !n || slot >= KEY_SLOTS || instance > 0xFFu ||
        !out || size < NBT_CAPTURE_KEY_ENVELOPE + n) {
        return 0;
    }
    memcpy(out, t->envelope, NBT_CAPTURE_KEY_ENVELOPE);
    m = out + DSI_HEADER_BYTES;
    m[16] = (unsigned char)KEY_FBLOCK;
    m[17] = (unsigned char)instance;
    m[18] = (unsigned char)(fkt & 0xFFu);
    m[19] = (unsigned char)(fkt >> 8);
    m[20] = 0x0Cu;
    m[21] = m[22] = m[23] = 0;
    m[28] = (unsigned char)n;
    m[29] = m[30] = m[31] = 0;
    memset(out + NBT_CAPTURE_KEY_ENVELOPE, 0, n);
    out[NBT_CAPTURE_KEY_ENVELOPE + slot] = down ? 1u : 0u;
    if (n == 8u) {
        out[NBT_CAPTURE_KEY_ENVELOPE + 7u] = 0x07u;
    }
    return NBT_CAPTURE_KEY_ENVELOPE + n;
}
