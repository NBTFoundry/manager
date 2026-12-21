// SPDX-License-Identifier: MPL-2.0
#include "dsi_clients.hpp"
#include "nbt/process/dsi_service.hpp"

#include "nbt/log.h"
#include "nbt/most/dsi_client.hpp"
#include "nbt/process/car_link_services.hpp"

#include <new>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

namespace nbt {
namespace process {

namespace {

const unsigned kBtSppNodes = 4;

uint32_t readLe32(const uint8_t *p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

void writeLe32(uint8_t *p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v & 0xffu);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xffu);
    p[2] = static_cast<uint8_t>((v >> 16) & 0xffu);
    p[3] = static_cast<uint8_t>((v >> 24) & 0xffu);
}

} // namespace

bool DsiService::handleWake() {
    char buf[32];
    bool stopNow = false;
    bool acceptNow = false;
    for (;;) {
        const ssize_t got = read(wake_[0], buf, sizeof(buf));
        if (got <= 0) {
            break;
        }
        for (ssize_t i = 0; i < got; ++i) {
            if (buf[i] == 'Q') {
                stopNow = true;
            } else if (buf[i] == 'A') {
                acceptNow = true;
            }
        }
    }
    if (!stopNow) {
        core::LockGuard lock(dsi::servicesLock);
        stopNow = stopping_;
    }
    if (stopNow) {
        return true;
    }
    if (acceptNow) {
        drainBtAccepts();
    }
    return false;
}

void DsiService::startClient(Service *s, const nbt_dsi_rule &rule) {
    const bool translateGap = btGapNbtApplies(rule);
    // role.interface: the library takes them apart.
    char role[NBT_DSI_NAME_PART_MAX + 1];
    memcpy(role, rule.name, rule.role_length);
    role[rule.role_length] = 0;
    const int targetMajor =
        translateGap ? static_cast<int>(kBtGapNbtMajor) : static_cast<int>(rule.major);
    const int targetMinor =
        translateGap ? static_cast<int>(kBtGapNbtMinor) : static_cast<int>(rule.minor);
    most::DsiClient *c = new (std::nothrow) most::DsiClient();
    const nbt_dsi_handlers handlers = dsi::handlers(s);
    // A client that did not start is never freed: the library may hold it.
    if (c && !c->start(library_[0] ? library_ : NULL, rule.name + rule.role_length + 1, role,
                       targetMajor, targetMinor, &handlers)) {
        core::LockGuard lock(dsi::servicesLock);
        s->client = c;
        s->translateGap23 = translateGap;
        if (translateGap) {
            nbt_logf("host %s: dsi: %s %u.%u started (for %u.%u)", app_, rule.name,
                     static_cast<unsigned>(targetMajor), static_cast<unsigned>(targetMinor),
                     rule.major, rule.minor);
        } else {
            nbt_logf("host %s: dsi: %s %u.%u started", app_, rule.name, rule.major, rule.minor);
        }
    } else {
        core::LockGuard lock(dsi::servicesLock);
        ++s->tries;
        note("host %s: dsi: %s did not start", app_, rule.name);
    }
}

uint32_t DsiService::prepareBtGapSend(Service *s, bool request, const nbt_dsi_datagram &d,
                                      bool *needReqSub) {
    *needReqSub = false;
    if (!s || !s->translateGap23) {
        return d.id;
    }
    if (!request) {
        if (d.id == kBtGapInfServiceRequest) {
            core::LockGuard lock(dsi::servicesLock);
            btGap_.appSubscribedReq = true;
            btGap_.carSubscribedReq = true;
        }
        return d.id;
    }
    char name[BtGapNbtState::kNameMax + 1];
    if (d.id == kBtGapEvoReqSppUuidRegister &&
        btGapParseSppRegisterName(d.body, d.size, name, sizeof(name))) {
        core::LockGuard lock(dsi::servicesLock);
        (void)btGap_.registerName(name);
        if (!btGap_.carSubscribedReq) {
            btGap_.carSubscribedReq = true;
            *needReqSub = true;
        }
    } else if (d.id == kBtGapEvoReqSppUuidDeregister &&
               btGapParseSppRegisterName(d.body, d.size, name, sizeof(name))) {
        core::LockGuard lock(dsi::servicesLock);
        btGap_.deregisterName(name);
    }
    return btGapNbtRequestId(d.id);
}

void DsiService::drainBtAccepts() {
    for (;;) {
        unsigned client = 0;
        char addr[BtGapNbtState::kAddrMax + 1];
        char svc[BtGapNbtState::kNameMax + 1];
        most::DsiClient *dsiClient = NULL;
        {
            core::LockGuard lock(dsi::servicesLock);
            if (!btGap_.popAccept(&client, addr, sizeof(addr), svc, sizeof(svc))) {
                break;
            }
            Service *s = client < NBT_DSI_CLIENTS ? bound_[client] : NULL;
            if (s && s->translateGap23 && s->attached && s->client) {
                dsiClient = s->client;
            }
        }
        if (!dsiClient) {
            continue;
        }
        unsigned chosen = 0;
        char nodePath[200];
        struct stat st;
        for (unsigned node = 0; node < kBtSppNodes; ++node) {
            if (sppNodePath(node, nodePath, sizeof(nodePath)) && stat(nodePath, &st) != 0) {
                chosen = node;
                break;
            }
        }
        char inst[16];
        snprintf(inst, sizeof(inst), "btspp%u", chosen);
        uint8_t payload[256];
        const size_t len = btGapEncodeServiceConnect(inst, addr, svc, payload, sizeof(payload));
        if (!len) {
            continue;
        }
        note("host %s: dsi: bt-gap accepting '%s' on %s", app_, svc, inst);
        (void)dsiClient->request(kBtGapNbtReqServiceConnect, payload, len);
    }
}

bool DsiService::filterBtGapMessage(unsigned client, Service *s, uint32_t *id, const uint8_t **body,
                                    uint32_t size, uint8_t mappedErr[4], size_t *zeroPad) {
    *zeroPad = 0;
    if (!s || !s->translateGap23) {
        return true;
    }
    if (btGapNbtIsInternalResponse(*id)) {
        if (*id == kBtGapNbtRspServiceConnect) {
            char svc[BtGapNbtState::kNameMax + 1];
            uint32_t err = 0;
            if (btGapParseServiceConnectResp(*body, size, svc, sizeof(svc), &err)) {
                note("host %s: dsi: bt-gap ServiceConnect '%s' error %u", app_, svc,
                     static_cast<unsigned>(err));
            }
        }
        return false;
    }
    if (*id == kBtGapInfServiceRequest) {
        char addr[BtGapNbtState::kAddrMax + 1];
        char svc[BtGapNbtState::kNameMax + 1];
        if (btGapParseServiceRequest(*body, size, addr, sizeof(addr), svc, sizeof(svc)) &&
            btGap_.isRegistered(svc) && btGap_.queueAccept(client, addr, svc) && wake_[1] >= 0) {
            const char byte = 'A';
            const ssize_t woke = write(wake_[1], &byte, 1);
            (void)woke;
        }
        if (!btGap_.appSubscribedReq) {
            return false;
        }
    }
    *id = btGapNbtResponseId(*id);
    if ((*id == kBtGapEvoRspSppUuidRegister || *id == kBtGapEvoRspSppUuidDeregister) &&
        size == 4u && *body) {
        writeLe32(mappedErr, btGapNbtMapError(readLe32(*body)));
        *body = mappedErr;
    }
    *zeroPad = btGapZeroPadCount(size);
    return true;
}

} // namespace process
} // namespace nbt
