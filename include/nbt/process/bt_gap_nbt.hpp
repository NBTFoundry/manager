// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PROCESS_BT_GAP_NBT_HPP
#define NBT_PROCESS_BT_GAP_NBT_HPP

/* Adaptation between Evo's BSS_GAP.SGBluetoothGap 35.0 (what shared apps such
 * as Android Auto speak and declare in their signed policies) and the original
 * NBT's BSS_GAP.SGBluetoothGap 23.1 (served over libsys_dsi_base.so.2).
 *
 * Derived facts (no BMW files):
 *  - Request/response IDs differ between 35.0 and 23.1; inform IDs match.
 *  - DSIWriteString2 in libsys_dsi_base.so.2 does not append trailing zero
 *    padding after the final string; GapReader expects 4-byte-aligned length.
 *  - Original NBT has no static BtCtrl_SPP* / ExtBox* slots, so incoming RFCOMM
 *    requests for app-registered SPP service names are accepted via
 *    ServiceConnect("BtCtrl", "btsppN", addr, svc), creating /dev/btsppN.
 *
 * Allocation-free and free of SDK headers (verify-sdkless). */

#include "nbt/dsi_policy.h"

#include <stddef.h>
#include <stdint.h>

namespace nbt {
namespace process {

extern const char kBtGapServiceName[];
/* The service name a phone's ServiceRequest carries for an app's SPP record as BMW's
 * logs show it (NBT-AAD's sppRequestHolds): "SPP", not the registered name. */
extern const char kBtGapGenericSpp[];

enum { kBtGapEvoMajor = 35, kBtGapEvoMinor = 0, kBtGapNbtMajor = 23, kBtGapNbtMinor = 1 };

static const uint32_t kBtGapEvoReqDeviceListGet = 0x13u;
static const uint32_t kBtGapEvoReqServiceListGet = 0x18u;
static const uint32_t kBtGapEvoReqSppUuidRegister = 0x2eu;
static const uint32_t kBtGapEvoReqSppUuidDeregister = 0x2fu;

static const uint32_t kBtGapEvoRspDeviceListGet = 0x80000028u;
static const uint32_t kBtGapEvoRspServiceListGet = 0x8000002du;
static const uint32_t kBtGapEvoRspSppUuidRegister = 0x80000043u;
static const uint32_t kBtGapEvoRspSppUuidDeregister = 0x80000044u;

static const uint32_t kBtGapNbtReqDeviceListGet = 0x11u;
static const uint32_t kBtGapNbtReqServiceListGet = 0x16u;
static const uint32_t kBtGapNbtReqServiceConnect = 0x18u;
static const uint32_t kBtGapNbtReqServiceDisconnect = 0x19u;
static const uint32_t kBtGapNbtReqSppUuidRegister = 0x2cu;
static const uint32_t kBtGapNbtReqSppUuidDeregister = 0x2du;

static const uint32_t kBtGapNbtRspDeviceListGet = 0x80000022u;
static const uint32_t kBtGapNbtRspServiceListGet = 0x80000027u;
static const uint32_t kBtGapNbtRspServiceConnect = 0x80000029u;
static const uint32_t kBtGapNbtRspServiceDisconnect = 0x8000002au;
static const uint32_t kBtGapNbtRspSppUuidRegister = 0x8000003du;
static const uint32_t kBtGapNbtRspSppUuidDeregister = 0x8000003eu;

static const uint32_t kBtGapInfServiceDisconnected = 0x80000007u;
static const uint32_t kBtGapInfServiceRequest = 0x80000009u;
static const uint32_t kBtGapInfServiceRequestComplete = 0x8000000au;
static const uint32_t kBtGapInfServiceRequestError = 0x8000000bu;

bool btGapNbtApplies(const nbt_dsi_rule &rule);
uint32_t btGapNbtRequestId(uint32_t evoId);
uint32_t btGapNbtResponseId(uint32_t nbtId);
bool btGapNbtIsInternalResponse(uint32_t nbtId);
uint32_t btGapNbtMapError(uint32_t nbtErr);
size_t btGapZeroPadCount(size_t size);

/* Reads one DSI string (LE u32 len including NUL, bytes, optional pad to 4 on
 * the final field). When `out` is NULL and `capacity` is 0, skips the string. */
bool btGapReadString(const uint8_t *data, size_t size, size_t *offset, char *out, size_t capacity);
/* Writes one DSI string (LE u32 len including NUL, bytes, zero-padded to 4). */
bool btGapWriteString(uint8_t *out, size_t capacity, size_t *offset, const char *text);

/* First DSI string of SppUuidRegister / SppUuidDeregister; false if empty or
 * matching a stock BMW profile name. */
bool btGapParseSppRegisterName(const uint8_t *body, size_t size, char *name, size_t capacity);
/* The `type` (0 DevA, 1 DevB) after SppUuidRegister's three strings. */
bool btGapParseSppRegisterType(const uint8_t *body, size_t size, uint32_t *type);
/* Parses ServiceRequest (0x80000009): skips friendly name, reads addr and svc. */
bool btGapParseServiceRequest(const uint8_t *body, size_t size, char *addr, size_t addrCap,
                              char *svc, size_t svcCap);
/* Parses ServiceConnect response (0x80000029): skips addr, reads svc and error. */
bool btGapParseServiceConnectResp(const uint8_t *body, size_t size, char *svc, size_t svcCap,
                                  uint32_t *errorOut);
/* Encodes ServiceConnect (0x18): ("BtCtrl", instance, addr, svc). Returns byte
 * count, or 0 on invalid arguments or overflow. */
size_t btGapEncodeServiceConnect(const char *instance, const char *addr, const char *svc,
                                 uint8_t *out, size_t capacity);

struct BtGapNbtState {
    enum { kNamesMax = 4, kNameMax = 31, kAcceptsMax = 4, kAddrMax = 31 };

    struct Accept {
        unsigned client;
        char addr[kAddrMax + 1];
        char svc[kNameMax + 1];
    };

    char names[kNamesMax][kNameMax + 1];
    bool appSubscribedReq;
    bool carSubscribedReq;
    Accept accepts[kAcceptsMax];
    unsigned acceptCount;

    void clear();
    bool registerName(const char *name);
    void deregisterName(const char *name);
    bool isRegistered(const char *name) const;
    /* The registered record a ServiceRequest for `svc` is for: its own name, or for the
     * generic "SPP" the first record held; NULL otherwise (left to iDrive: never a stock
     * profile, never "SPP" while nothing is registered). */
    const char *recordFor(const char *svc) const;
    bool queueAccept(unsigned client, const char *addr, const char *svc);
    bool popAccept(unsigned *client, char *addr, size_t addrCap, char *svc, size_t svcCap);
};

} // namespace process
} // namespace nbt

#endif
