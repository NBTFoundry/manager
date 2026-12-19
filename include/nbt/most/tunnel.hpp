// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_MOST_TUNNEL_HPP
#define NBT_MOST_TUNNEL_HPP
/* The head unit's MOST diagnosis tunnel (docs/engine-diagnostics.md): one UDS
 * request for one control unit, carried by routine 0x0F0B of FBlock 0x06
 * (Diagnosis), instance 0xF0, function 0x050, to the ring node that hosts it.
 *
 *   request: [source 0x63][instance] 31 01 0F 0B <ecu> <length u16 BE> <UDS>
 *   report:  [2 bytes] 71 01 0F 0B <ecu> <length u16 BE> <the unit's answer>
 *            [2 bytes] 7F 31 <code>: the tunnel refused (0x78: still working)
 */
#include <stddef.h>
#include <stdint.h>

namespace nbt {
namespace most {

static const uint8_t kTunnelFblock = 0x06;
static const uint8_t kTunnelInstance = 0xF0;
static const uint16_t kTunnelFunction = 0x050;
static const uint16_t kTunnelKey = (uint16_t)(kTunnelFblock << 8 | kTunnelInstance);
static const uint16_t kTunnelRoutine = 0x0F0B;
static const uint8_t kTunnelSource = 0x63; // the head unit's diagnostic address
// The longest UDS request sent through the tunnel. Requests up to 16 bytes
// are known to be carried; longer ones (a headlight routine start is 28)
// are attempted and the tunnel itself refuses what it cannot carry, which
// the caller already reports as no route.
static const size_t kTunnelRequestMax = 64;
static const size_t kTunnelFrameMax = 9 + kTunnelRequestMax;

/* The tunnel's request for `uds` to `ecu` into `out`: its length, or 0 when
 * `uds` is empty, longer than kTunnelRequestMax, or `out` too small. */
size_t tunnelFrame(uint8_t ecu, const uint8_t *uds, size_t size, uint8_t *out, size_t capacity);

enum TunnelReply {
    TunnelUnrelated, // not about this request: another unit, service or format
    TunnelPending,   // the tunnel or the unit still works on it
    TunnelRefused,   // the tunnel refused it; `code` says why
    TunnelAnswer     // the unit's answer, positive or 7F negative, at `answer`
};

/* Reads a report of the tunnel's function against the request in flight:
 * `request` (its UDS bytes) to `ecu`. A positive answer must echo the
 * request's identifier or sub-function; `answer` points into `data`. */
TunnelReply tunnelReply(const uint8_t *data, size_t size, uint8_t ecu, const uint8_t *request,
                        size_t requestSize, const uint8_t **answer, size_t *answerSize,
                        uint8_t *code);

} // namespace most
} // namespace nbt

#endif
