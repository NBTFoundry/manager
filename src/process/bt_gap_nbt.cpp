// SPDX-License-Identifier: MPL-2.0
#include "nbt/process/bt_gap_nbt.hpp"

#include "nbt/dsi_wire.h"
#include "nbt/platform/unit.hpp"

#include <string.h>

namespace nbt {
namespace process {

const char kBtGapServiceName[] = "BSS_GAP.SGBluetoothGap";
const char kBtGapGenericSpp[] = "SPP";

namespace {

const char *const kStockProfiles[] = {"HFPGW", "DUNGW",      "PAN_NAP", "A2DP_SOURCE", "A2DP_SINK",
                                      "AVRCP", "OPP_CLIENT", "HID",     "IAP",         "SPP"};

uint32_t le32(const uint8_t *p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

bool isStockProfile(const char *name) {
    for (size_t i = 0; i < sizeof(kStockProfiles) / sizeof(kStockProfiles[0]); ++i) {
        if (!strcmp(name, kStockProfiles[i])) {
            return true;
        }
    }
    return false;
}

} // namespace

bool btGapNbtApplies(const nbt_dsi_rule &rule) {
    return platform::unit().mostClient == platform::kDsiFunctions &&
           !strcmp(rule.name, kBtGapServiceName) && rule.major == kBtGapEvoMajor &&
           rule.minor == kBtGapEvoMinor;
}

uint32_t btGapNbtRequestId(uint32_t evoId) {
    switch (evoId) {
    case kBtGapEvoReqDeviceListGet:
        return kBtGapNbtReqDeviceListGet;
    case kBtGapEvoReqServiceListGet:
        return kBtGapNbtReqServiceListGet;
    case kBtGapEvoReqSppUuidRegister:
        return kBtGapNbtReqSppUuidRegister;
    case kBtGapEvoReqSppUuidDeregister:
        return kBtGapNbtReqSppUuidDeregister;
    default:
        return evoId;
    }
}

uint32_t btGapNbtResponseId(uint32_t nbtId) {
    switch (nbtId) {
    case kBtGapNbtRspDeviceListGet:
        return kBtGapEvoRspDeviceListGet;
    case kBtGapNbtRspServiceListGet:
        return kBtGapEvoRspServiceListGet;
    case kBtGapNbtRspSppUuidRegister:
        return kBtGapEvoRspSppUuidRegister;
    case kBtGapNbtRspSppUuidDeregister:
        return kBtGapEvoRspSppUuidDeregister;
    default:
        return nbtId;
    }
}

bool btGapNbtIsInternalResponse(uint32_t nbtId) {
    return nbtId == kBtGapNbtRspServiceConnect || nbtId == kBtGapNbtRspServiceDisconnect;
}

uint32_t btGapNbtMapError(uint32_t nbtErr) {
    if (nbtErr == 12u) {
        return 13u; // NO_SLC
    }
    if (nbtErr == 13u) {
        return 14u; // PAGE_TIMEOUT
    }
    return nbtErr;
}

size_t btGapZeroPadCount(size_t size) {
    const size_t pad = (4u - (size & 3u)) & 3u;
    return size <= NBT_DSI_WIRE_BODY_MAX && size + pad <= NBT_DSI_WIRE_BODY_MAX ? pad : 0u;
}

bool btGapReadString(const uint8_t *data, size_t size, size_t *offset, char *out, size_t capacity) {
    if (!data || !offset || (!out && capacity) || (out && !capacity) || *offset > size ||
        size - *offset < 4u) {
        return false;
    }
    const uint32_t len = le32(data + *offset);
    const size_t bodyAt = *offset + 4u;
    const size_t remain = size - bodyAt;
    if (!len || len > remain) {
        return false;
    }
    if (out) {
        size_t strLen = 0;
        while (strLen < len && data[bodyAt + strLen]) {
            ++strLen;
        }
        if (strLen >= capacity) {
            return false;
        }
        if (strLen) {
            memcpy(out, data + bodyAt, strLen);
        }
        out[strLen] = 0;
    }
    const size_t padded = (static_cast<size_t>(len) + 3u) & ~static_cast<size_t>(3u);
    *offset = bodyAt + (padded <= remain ? padded : remain);
    return true;
}

bool btGapWriteString(uint8_t *out, size_t capacity, size_t *offset, const char *text) {
    if (!out || !offset || !text || *offset > capacity) {
        return false;
    }
    const size_t strLen = strlen(text);
    if (strLen >= NBT_DSI_WIRE_BODY_MAX) {
        return false;
    }
    const size_t rawLen = strLen + 1u;
    const size_t padded = (rawLen + 3u) & ~static_cast<size_t>(3u);
    if (capacity - *offset < 4u + padded) {
        return false;
    }
    const uint32_t len = static_cast<uint32_t>(rawLen);
    out[*offset + 0] = static_cast<uint8_t>(len & 0xffu);
    out[*offset + 1] = static_cast<uint8_t>((len >> 8) & 0xffu);
    out[*offset + 2] = static_cast<uint8_t>((len >> 16) & 0xffu);
    out[*offset + 3] = static_cast<uint8_t>((len >> 24) & 0xffu);
    memcpy(out + *offset + 4u, text, rawLen);
    if (padded > rawLen) {
        memset(out + *offset + 4u + rawLen, 0, padded - rawLen);
    }
    *offset += 4u + padded;
    return true;
}

bool btGapParseSppRegisterName(const uint8_t *body, size_t size, char *name, size_t capacity) {
    size_t offset = 0;
    if (!name || !capacity || !btGapReadString(body, size, &offset, name, capacity) || !name[0] ||
        isStockProfile(name)) {
        if (name && capacity) {
            name[0] = 0;
        }
        return false;
    }
    return true;
}

bool btGapParseSppRegisterType(const uint8_t *body, size_t size, uint32_t *type) {
    size_t offset = 0;
    if (!type || !btGapReadString(body, size, &offset, NULL, 0) ||
        !btGapReadString(body, size, &offset, NULL, 0) ||
        !btGapReadString(body, size, &offset, NULL, 0) || offset > size || size - offset < 4u) {
        return false;
    }
    *type = le32(body + offset);
    return true;
}

bool btGapParseServiceRequest(const uint8_t *body, size_t size, char *addr, size_t addrCap,
                              char *svc, size_t svcCap) {
    size_t offset = 0;
    if (!addr || !addrCap || !svc || !svcCap || !btGapReadString(body, size, &offset, NULL, 0) ||
        !btGapReadString(body, size, &offset, addr, addrCap) || !addr[0] ||
        !btGapReadString(body, size, &offset, svc, svcCap) || !svc[0]) {
        if (addr && addrCap) {
            addr[0] = 0;
        }
        if (svc && svcCap) {
            svc[0] = 0;
        }
        return false;
    }
    return true;
}

bool btGapParseServiceConnectResp(const uint8_t *body, size_t size, char *svc, size_t svcCap,
                                  uint32_t *errorOut) {
    size_t offset = 0;
    if (!svc || !svcCap || !errorOut || !btGapReadString(body, size, &offset, NULL, 0) ||
        !btGapReadString(body, size, &offset, svc, svcCap) || !svc[0] || offset > size ||
        size - offset < 4u) {
        if (svc && svcCap) {
            svc[0] = 0;
        }
        return false;
    }
    *errorOut = le32(body + offset);
    return true;
}

size_t btGapEncodeServiceConnect(const char *instance, const char *addr, const char *svc,
                                 uint8_t *out, size_t capacity) {
    if (!instance || !instance[0] || !addr || !addr[0] || !svc || !svc[0] || !out) {
        return 0;
    }
    size_t offset = 0;
    if (!btGapWriteString(out, capacity, &offset, "BtCtrl") ||
        !btGapWriteString(out, capacity, &offset, instance) ||
        !btGapWriteString(out, capacity, &offset, addr) ||
        !btGapWriteString(out, capacity, &offset, svc)) {
        return 0;
    }
    return offset;
}

void BtGapNbtState::clear() {
    memset(names, 0, sizeof(names));
    appSubscribedReq = false;
    carSubscribedReq = false;
    memset(accepts, 0, sizeof(accepts));
    acceptCount = 0;
}

bool BtGapNbtState::registerName(const char *name) {
    if (!name || !name[0] || strlen(name) > kNameMax) {
        return false;
    }
    int freeSlot = -1;
    for (unsigned i = 0; i < kNamesMax; ++i) {
        if (!strcmp(names[i], name)) {
            return true;
        }
        if (freeSlot < 0 && !names[i][0]) {
            freeSlot = static_cast<int>(i);
        }
    }
    if (freeSlot < 0) {
        return false;
    }
    const size_t len = strlen(name) + 1u;
    memcpy(names[freeSlot], name, len);
    return true;
}

void BtGapNbtState::deregisterName(const char *name) {
    if (!name || !name[0]) {
        return;
    }
    for (unsigned i = 0; i < kNamesMax; ++i) {
        if (!strcmp(names[i], name)) {
            names[i][0] = 0;
        }
    }
}

bool BtGapNbtState::isRegistered(const char *name) const {
    if (!name || !name[0]) {
        return false;
    }
    for (unsigned i = 0; i < kNamesMax; ++i) {
        if (names[i][0] && !strcmp(names[i], name)) {
            return true;
        }
    }
    return false;
}

const char *BtGapNbtState::recordFor(const char *svc) const {
    if (!svc || !svc[0]) {
        return NULL;
    }
    const bool generic = !strcmp(svc, kBtGapGenericSpp);
    for (unsigned pass = 0; pass < (generic ? 2u : 1u); ++pass) {
        for (unsigned i = 0; i < kNamesMax; ++i) {
            if (names[i][0] && (pass || !strcmp(names[i], svc))) {
                return names[i];
            }
        }
    }
    return NULL;
}

bool BtGapNbtState::queueAccept(unsigned client, const char *addr, const char *svc) {
    if (!addr || !addr[0] || strlen(addr) > kAddrMax || !svc || !svc[0] || strlen(svc) > kNameMax) {
        return false;
    }
    for (unsigned i = 0; i < acceptCount; ++i) {
        if (accepts[i].client == client && !strcmp(accepts[i].addr, addr) &&
            !strcmp(accepts[i].svc, svc)) {
            return false;
        }
    }
    if (acceptCount >= kAcceptsMax) {
        return false;
    }
    Accept &slot = accepts[acceptCount++];
    slot.client = client;
    memcpy(slot.addr, addr, strlen(addr) + 1u);
    memcpy(slot.svc, svc, strlen(svc) + 1u);
    return true;
}

bool BtGapNbtState::popAccept(unsigned *client, char *addr, size_t addrCap, char *svc,
                              size_t svcCap) {
    if (!acceptCount || !client || !addr || !svc) {
        return false;
    }
    const Accept &front = accepts[0];
    const size_t addrLen = strlen(front.addr) + 1u;
    const size_t svcLen = strlen(front.svc) + 1u;
    const bool fits = addrLen <= addrCap && svcLen <= svcCap;
    if (fits) {
        *client = front.client;
        memcpy(addr, front.addr, addrLen);
        memcpy(svc, front.svc, svcLen);
    }
    for (unsigned i = 1; i < acceptCount; ++i) {
        accepts[i - 1] = accepts[i];
    }
    memset(&accepts[--acceptCount], 0, sizeof(accepts[0]));
    return fits;
}

} // namespace process
} // namespace nbt
