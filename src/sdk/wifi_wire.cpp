// SPDX-License-Identifier: MPL-2.0
// Bridge capability `wifi`'s datagrams (include/nbt/wifi_wire.h). The NBT App
// SDK carries a verbatim copy of this reader.
#include "nbt/wifi_wire.h"

#include <string.h>

namespace {

// QNX 6.5's libc has no strnlen.
size_t boundedLength(const char *text, size_t max) {
    size_t n = 0;
    while (n < max && text[n]) {
        ++n;
    }
    return n;
}

bool printable(const char *text, size_t size) {
    for (size_t i = 0; i < size; ++i) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        if (c < 0x20 || c == 0x7f) {
            return false;
        }
    }
    return true;
}

bool ifnameValid(const char *text, size_t size) {
    if (!size || size > NBT_WIFI_IFNAME_MAX || text[0] < 'a' || text[0] > 'z') {
        return false;
    }
    for (size_t i = 0; i < size; ++i) {
        const char c = text[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))) {
            return false;
        }
    }
    return true;
}

// One length-prefixed field into `out` (with its terminator), at most `max`
// bytes; false when it does not fit what is left.
bool takeText(const uint8_t *data, size_t size, size_t *pos, char *out, size_t max) {
    if (*pos >= size) {
        return false;
    }
    const size_t n = data[(*pos)++];
    if (n > max || n > size - *pos) {
        return false;
    }
    memcpy(out, data + *pos, n);
    out[n] = 0;
    *pos += n;
    return printable(out, n);
}

bool putText(const char *text, size_t max, uint8_t *out, size_t capacity, size_t *pos) {
    const size_t n = boundedLength(text, max + 1);
    if (n > max || !printable(text, n) || 1 + n > capacity - *pos) {
        return false;
    }
    out[(*pos)++] = static_cast<uint8_t>(n);
    memcpy(out + *pos, text, n);
    *pos += n;
    return true;
}

void header(uint8_t kind, uint8_t network, uint8_t argument, uint8_t *out) {
    out[0] = NBT_WIFI_WIRE_VERSION;
    out[1] = kind;
    out[2] = network;
    out[3] = argument;
}

} // namespace

int nbt_wifi_wire_ask(uint8_t network, uint8_t *out, size_t capacity) {
    if (!out || capacity < NBT_WIFI_WIRE_HEADER || network > NBT_WIFI_DIRECT) {
        return -1;
    }
    header(NBT_WIFI_ASK, network, 0, out);
    return static_cast<int>(NBT_WIFI_WIRE_HEADER);
}

int nbt_wifi_wire_answer(const nbt_wifi_ap *ap, uint8_t *out, size_t capacity) {
    if (!ap || !out || capacity < NBT_WIFI_WIRE_HEADER || ap->network > NBT_WIFI_DIRECT ||
        ap->up > NBT_WIFI_UP || ap->passes > NBT_WIFI_PASSES) {
        return -1;
    }
    header(NBT_WIFI_AP, ap->network, ap->up, out);
    size_t pos = NBT_WIFI_WIRE_HEADER;
    if (!putText(ap->ssid, NBT_WIFI_SSID_MAX, out, capacity, &pos) || pos >= capacity) {
        return -1;
    }
    out[pos++] = ap->passes;
    for (unsigned i = 0; i < ap->passes; ++i) {
        const size_t n = boundedLength(ap->pass[i], NBT_WIFI_PASS_MAX + 1);
        if (n < 8 || !putText(ap->pass[i], NBT_WIFI_PASS_MAX, out, capacity, &pos)) {
            return -1;
        }
    }
    const size_t ifname = boundedLength(ap->ifname, NBT_WIFI_IFNAME_MAX + 1);
    if (10 > capacity - pos || !ifnameValid(ap->ifname, ifname)) {
        return -1;
    }
    memcpy(out + pos, ap->bssid, 6);
    memcpy(out + pos + 6, ap->ip, 4);
    pos += 10;
    if (!putText(ap->ifname, NBT_WIFI_IFNAME_MAX, out, capacity, &pos)) {
        return -1;
    }
    return static_cast<int>(pos);
}

int nbt_wifi_wire_decode(const uint8_t *data, size_t size, uint8_t *kind, uint8_t *network,
                         nbt_wifi_ap *ap) {
    if (!data || !kind || !network || size < NBT_WIFI_WIRE_HEADER || size > NBT_WIFI_WIRE_MAX ||
        data[0] != NBT_WIFI_WIRE_VERSION || data[2] > NBT_WIFI_DIRECT) {
        return -1;
    }
    if (data[1] == NBT_WIFI_ASK) {
        if (size != NBT_WIFI_WIRE_HEADER || data[3]) {
            return -1;
        }
        *kind = data[1];
        *network = data[2];
        return 0;
    }
    if (data[1] != NBT_WIFI_AP || data[3] > NBT_WIFI_UP) {
        return -1;
    }
    nbt_wifi_ap parsed;
    memset(&parsed, 0, sizeof(parsed));
    parsed.network = data[2];
    parsed.up = data[3];
    size_t pos = NBT_WIFI_WIRE_HEADER;
    if (!takeText(data, size, &pos, parsed.ssid, NBT_WIFI_SSID_MAX) || pos >= size ||
        data[pos] > NBT_WIFI_PASSES) {
        return -1;
    }
    parsed.passes = data[pos++];
    for (unsigned i = 0; i < parsed.passes; ++i) {
        if (!takeText(data, size, &pos, parsed.pass[i], NBT_WIFI_PASS_MAX) ||
            strlen(parsed.pass[i]) < 8) {
            return -1;
        }
    }
    if (10 > size - pos) {
        return -1;
    }
    memcpy(parsed.bssid, data + pos, 6);
    memcpy(parsed.ip, data + pos + 6, 4);
    pos += 10;
    if (!takeText(data, size, &pos, parsed.ifname, NBT_WIFI_IFNAME_MAX) ||
        !ifnameValid(parsed.ifname, strlen(parsed.ifname)) || pos != size) {
        return -1;
    }
    *kind = data[1];
    *network = data[2];
    if (ap) {
        *ap = parsed;
    }
    memset(&parsed, 0, sizeof(parsed));
    return 0;
}
