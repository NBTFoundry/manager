// SPDX-License-Identifier: MPL-2.0
#include "nbt/most/tunnel.hpp"

#include <string.h>

namespace nbt {
namespace most {
namespace {

// What a positive answer repeats of its request after the service byte.
size_t echoed(uint8_t service) {
    switch (service) {
    case 0x22: // data identifier
    case 0x2E:
    case 0x2F:
        return 2;
    case 0x31: // sub-function and routine
        return 3;
    case 0x01: // OBD parameter identifier
    case 0x10: // sub-function
    case 0x19:
    case 0x2C:
    case 0x3E:
        return 1;
    default:
        return 0;
    }
}

} // namespace

size_t tunnelFrame(uint8_t ecu, const uint8_t *uds, size_t size, uint8_t *out, size_t capacity) {
    if (!uds || !size || size > kTunnelRequestMax || !out || capacity < 9 + size) {
        return 0;
    }
    out[0] = kTunnelSource;
    out[1] = kTunnelInstance;
    out[2] = 0x31; // RoutineControl, start
    out[3] = 0x01;
    out[4] = (uint8_t)(kTunnelRoutine >> 8);
    out[5] = (uint8_t)kTunnelRoutine;
    out[6] = ecu;
    out[7] = 0;
    out[8] = (uint8_t)size;
    memcpy(out + 9, uds, size);
    return 9 + size;
}

TunnelReply tunnelReply(const uint8_t *data, size_t size, uint8_t ecu, const uint8_t *request,
                        size_t requestSize, const uint8_t **answer, size_t *answerSize,
                        uint8_t *code) {
    if (!data || size < 5 || !request || !requestSize) {
        return TunnelUnrelated;
    }
    const uint8_t *p = data + 2; // after [source][instance]
    const size_t n = size - 2;
    if (p[0] == 0x7F && p[1] == 0x31) {
        *code = p[2];
        return p[2] == 0x78 ? TunnelPending : TunnelRefused;
    }
    if (n < 7 || p[0] != 0x71 || p[1] != 0x01 || p[2] != (uint8_t)(kTunnelRoutine >> 8) ||
        p[3] != (uint8_t)kTunnelRoutine || p[4] != ecu) {
        return TunnelUnrelated;
    }
    const size_t length = (size_t)p[5] << 8 | p[6];
    const uint8_t *inner = p + 7;
    if (!length || length > n - 7) {
        return TunnelUnrelated;
    }
    if (inner[0] == 0x7F) {
        if (length < 3 || inner[1] != request[0]) {
            return TunnelUnrelated;
        }
        if (inner[2] == 0x78) {
            return TunnelPending;
        }
    } else {
        const size_t echo = echoed(request[0]);
        const size_t compared = echo < requestSize - 1 ? echo : requestSize - 1;
        if (inner[0] != (uint8_t)(request[0] + 0x40) || length < 1 + compared ||
            memcmp(inner + 1, request + 1, compared) != 0) {
            return TunnelUnrelated;
        }
    }
    *answer = inner;
    *answerSize = length;
    return TunnelAnswer;
}

} // namespace most
} // namespace nbt
