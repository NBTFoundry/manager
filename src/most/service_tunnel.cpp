// SPDX-License-Identifier: MPL-2.0
/* The host's MOST client as the head unit's diagnosis tunnel for `diag`
 * (include/nbt/most/tunnel.hpp, docs/diag-bridge.md): one request at a time
 * from the diag thread, its report taken on the DSI thread. */
#include "nbt/dsi.h"
#include "nbt/log.h"
#include "nbt/most/service.hpp"
#include "nbt/most_service.h"
#include "nbt/util.h"

#include <string.h>
#include <time.h>

namespace nbt {
namespace most {
namespace {

// The diagnosis tunnel's wait (docs/diag-bridge.md): at least 2 s, as long
// again after each "still working", five times at most.
const uint64_t kTunnelWaitMs = 2000;
const unsigned kTunnelExtensions = 5;
const unsigned kTunnelErrorsLogged = 4;

} // namespace

void MostService::onTunnel(const nbt_most_message &message) {
    static unsigned errorsLogged = 0;
    pthread_mutex_lock(&waitLock_);
    if (wait_.active && wait_.outcome < 0) {
        const uint8_t *answer = NULL;
        size_t size = 0;
        uint8_t code = 0;
        if (message.op == 0xF) { // an error report: whose is unknown, so only logged
            if (errorsLogged < kTunnelErrorsLogged) {
                ++errorsLogged;
                nbt_logf("MOST %s: diagnosis tunnel error report %02X %02X", session_.clientName(),
                         message.length > 0 ? (unsigned)message.data[0] : 0u,
                         message.length > 1 ? (unsigned)message.data[1] : 0u);
            }
        } else {
            switch (tunnelReply(message.data, message.length, wait_.ecu, wait_.request,
                                wait_.requestSize, &answer, &size, &code)) {
            case TunnelPending:
                wait_.pending = true;
                break;
            case TunnelRefused:
                wait_.code = code;
                wait_.outcome = NBT_MOST_TUNNEL_REFUSED;
                break;
            case TunnelAnswer:
                wait_.answerSize = size < sizeof(wait_.answer) ? size : sizeof(wait_.answer);
                memcpy(wait_.answer, answer, wait_.answerSize);
                wait_.outcome = NBT_MOST_TUNNEL_ANSWER;
                break;
            case TunnelUnrelated:
                break;
            }
        }
        pthread_cond_broadcast(&waitCond_);
    }
    pthread_mutex_unlock(&waitLock_);
}

bool MostService::tunnelReady() {
    return started_ && tunnel_ && session_.tunnelNode() != 0;
}

int MostService::tunnelRequest(uint8_t ecu, const uint8_t *uds, size_t size, uint8_t *answer,
                               size_t capacity, size_t *answerSize, int timeoutMs, uint8_t *code) {
    uint8_t frame[kTunnelFrameMax];
    const size_t n = tunnelFrame(ecu, uds, size, frame, sizeof(frame));
    uint64_t now = 0;
    *answerSize = 0;
    *code = 0;
    if (!started_ || !tunnel_ || !n || nbt_monotonic_ms(&now)) {
        return NBT_MOST_TUNNEL_UNAVAILABLE;
    }
    core::LockGuard serial(tunnelLock_);
    size_t length = 0;
    if (session_.prepareTunnel(frame, n, now, tunnelPayload_, sizeof(tunnelPayload_), &length) !=
        NBT_MOST_SENT) {
        return NBT_MOST_TUNNEL_UNAVAILABLE;
    }
    pthread_mutex_lock(&waitLock_);
    wait_.active = true;
    wait_.ecu = ecu;
    memcpy(wait_.request, uds, size);
    wait_.requestSize = size;
    wait_.pending = false;
    wait_.outcome = -1;
    wait_.code = 0;
    wait_.answerSize = 0;
    pthread_mutex_unlock(&waitLock_);
    const bool sent = nbt_dsi_request(NBT_MOST_REQ_PROCESS_MESSAGE, tunnelPayload_, length) == 0;
    const uint64_t wait = timeoutMs > (int)kTunnelWaitMs ? (uint64_t)timeoutMs : kTunnelWaitMs;
    uint64_t deadline = now + wait;
    unsigned extended = 0;
    pthread_mutex_lock(&waitLock_);
    while (sent && wait_.outcome < 0) {
        if (nbt_monotonic_ms(&now)) {
            break;
        }
        if (wait_.pending) {
            wait_.pending = false;
            if (extended < kTunnelExtensions) {
                ++extended;
                deadline = now + wait;
            }
        }
        if (now >= deadline) {
            break;
        }
        // Slices of at most 100 ms against the wall clock: the deadline is monotonic.
        const uint64_t slice = deadline - now < 100 ? deadline - now : 100;
        struct timespec until;
        clock_gettime(CLOCK_REALTIME, &until);
        until.tv_nsec += (long)(slice * 1000000u);
        if (until.tv_nsec >= 1000000000L) {
            until.tv_sec += until.tv_nsec / 1000000000L;
            until.tv_nsec %= 1000000000L;
        }
        (void)pthread_cond_timedwait(&waitCond_, &waitLock_, &until);
    }
    const int outcome = !sent               ? NBT_MOST_TUNNEL_UNAVAILABLE
                        : wait_.outcome < 0 ? NBT_MOST_TUNNEL_TIMEOUT
                                            : wait_.outcome;
    if (outcome == NBT_MOST_TUNNEL_ANSWER) {
        *answerSize = wait_.answerSize < capacity ? wait_.answerSize : capacity;
        memcpy(answer, wait_.answer, *answerSize);
    }
    *code = wait_.code;
    wait_.active = false;
    pthread_mutex_unlock(&waitLock_);
    return outcome;
}

void MostService::onData(uint32_t id, const unsigned char *bytes, uint32_t length) {
    if (id == NBT_MOST_INFO_CLIENT) {
        onClient(bytes, length);
    } else if (id == NBT_MOST_ATTR_COMM_STATE) {
        onCommState(bytes, length);
    } else if (id == NBT_MOST_ATTR_REGISTRY) {
        onRegistry(bytes, length);
    } else if (id == NBT_MOST_INFO_MESSAGE) {
        onMessage(bytes, length);
    }
}

} // namespace most
} // namespace nbt
