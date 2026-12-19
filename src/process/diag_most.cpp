// SPDX-License-Identifier: MPL-2.0
/* Without a gateway, `diag` goes through the head unit's MOST diagnosis
 * tunnel (docs/diag-bridge.md), and tries the gateway again once a minute. */
#include "nbt/log.h"
#include "nbt/most/tunnel.hpp"
#include "nbt/most_service.h"
#include "nbt/process/diag_service.hpp"
#include "nbt/util.h"

#include <poll.h>

namespace nbt {
namespace process {
namespace {

const uint64_t kGatewayRetryMs = 60000;
// Through the MOST tunnel, the gateway's retry waits less for its answer.
const int kConnectMs = 500, kRetryConnectMs = 400;
// The tunnel refuses with 31 21 (busy, repeat the request) while it still
// waits for a unit's answer we gave up on (car, 1 Dec: five units refused
// within 0.2 s after a gearbox's silent OBD request). Asked again every
// 200 ms within the request's own time, 2 s at least.
const uint8_t kTunnelBusy = 0x21;
const int kBusyRetryMs = 200;
const uint64_t kBusyWaitMinMs = 2000;

} // namespace

bool DiagService::stopping() const {
    struct pollfd p[2] = {{wake_[0], POLLIN, 0}, {fd_, 0, 0}};
    const nfds_t count = fd_ >= 0 ? 2 : 1;
    return poll(p, count, 0) > 0;
}

bool DiagService::useGateway(uint64_t now) {
    if (hsfz_.connected()) {
        return true;
    }
    if (viaMost_ && now - gatewayTriedMs_ < kGatewayRetryMs) {
        return false;
    }
    gatewayTriedMs_ = now;
    if (hsfz_.connect(ip_, port_, viaMost_ ? kRetryConnectMs : kConnectMs)) {
        if (viaMost_) {
            viaMost_ = false;
            nbt_logf("host %s: diag: the gateway answers again; the MOST tunnel is left", app_);
        }
        return true;
    }
    if (stopping()) {
        return false;
    }
    if (!viaMost_) {
        // Once a minute: say what was tried, and look for the gateway.
        const bool search = !failLogMs_ || now - failLogMs_ > kGatewayRetryMs;
        failLogMs_ = search ? now : failLogMs_;
        if (search && findGateway()) {
            return true;
        }
        if (nbt_most_tunnel_ready()) {
            viaMost_ = true;
            nbt_logf("host %s: diag: no gateway; through the head unit's MOST tunnel, the "
                     "gateway tried again each minute",
                     app_);
        }
    }
    return false;
}

void DiagService::answerViaMost(const nbt_diag_request &request, unsigned kind) {
    uint8_t answer[NBT_DIAG_WIRE_REPLY_MAX];
    size_t size = 0;
    uint8_t code = 0;
    int result = NBT_MOST_TUNNEL_UNAVAILABLE;
    uint64_t start = 0, now = 0;
    const uint64_t budget =
        request.timeout_ms > kBusyWaitMinMs ? request.timeout_ms : kBusyWaitMinMs;
    unsigned busy = 0;
    while (viaMost_ && !stopping()) {
        result = nbt_most_tunnel_request(request.ecu, request.uds, request.size, answer,
                                         sizeof(answer), &size, request.timeout_ms, &code);
        if (result != NBT_MOST_TUNNEL_REFUSED || code != kTunnelBusy || nbt_monotonic_ms(&now)) {
            break;
        }
        start = busy++ ? start : now;
        if (now - start + kBusyRetryMs > budget) {
            break;
        }
        struct pollfd stopWatch = {wake_[0], POLLIN, 0};
        if (poll(&stopWatch, 1, kBusyRetryMs) > 0) {
            break;
        }
    }
    const bool stillBusy = result == NBT_MOST_TUNNEL_REFUSED && code == kTunnelBusy;
    if (busy) {
        nbt_logf("host %s: diag: the MOST tunnel was busy; %02x to %02x asked %u times, then %s",
                 app_, request.uds[0], request.ecu, busy + (stillBusy ? 0 : 1),
                 stillBusy                           ? "still busy"
                 : result == NBT_MOST_TUNNEL_ANSWER  ? "answered"
                 : result == NBT_MOST_TUNNEL_TIMEOUT ? "no answer"
                                                     : "refused");
    }
    logChange(kind, request, result == NBT_MOST_TUNNEL_ANSWER && size && answer[0] != 0x7F);
    const uint8_t via = viaMost_ ? NBT_DIAG_VIA_MOST : NBT_DIAG_VIA_NONE;
    if (result == NBT_MOST_TUNNEL_ANSWER && size) {
        reply(request.ecu, request.id, NBT_DIAG_OK, via, answer, size);
        return;
    }
    if (result == NBT_MOST_TUNNEL_TIMEOUT) {
        reply(request.ecu, request.id, NBT_DIAG_TIMEOUT, via, NULL, 0);
        return;
    }
    // No route to that unit, or for that request: said once per unit.
    uint8_t &bit = mostLogged_[request.ecu / 8];
    const uint8_t mask = static_cast<uint8_t>(1u << (request.ecu % 8));
    if (result == NBT_MOST_TUNNEL_REFUSED && !(bit & mask)) {
        bit = static_cast<uint8_t>(bit | mask);
        nbt_logf("host %s: diag: the MOST tunnel refuses %02x to %02x (31 %02x)", app_,
                 request.uds[0], request.ecu, code);
    } else if (viaMost_ && result == NBT_MOST_TUNNEL_UNAVAILABLE && !unsentLogged_) {
        unsentLogged_ = true;
        nbt_logf("host %s: diag: %02x to %02x not sent through the MOST tunnel (%u bytes, at "
                 "most %u; or the tunnel is gone)",
                 app_, request.uds[0], request.ecu, static_cast<unsigned>(request.size),
                 static_cast<unsigned>(most::kTunnelRequestMax));
    }
    if (!viaMost_) {
        unlease();
    }
    reply(request.ecu, request.id, NBT_DIAG_NO_ROUTE, via, NULL, 0);
}

void DiagService::logChange(unsigned kind, const nbt_diag_request &request, bool done) {
    if (kind & (NBT_DIAG_CLEAR | NBT_DIAG_CONTROL)) {
        nbt_logf("host %s: diag %s %02x on %02x%s: %s", app_,
                 kind & NBT_DIAG_CLEAR ? "clear" : "control", request.uds[0], request.ecu,
                 viaMost_ ? " (MOST)" : "", done ? "done" : "not done");
    }
}

} // namespace process
} // namespace nbt
