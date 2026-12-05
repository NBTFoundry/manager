// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_TAP_WIRE_H
#define NBT_TAP_WIRE_H
/* Bridge capability `tap` (bridge 1.21): copies of the car's network
 * traffic to the ports the application's signed policy names
 * (include/nbt/tap_policy.h, docs/tap-bridge.md). Its peers still get every
 * packet; nothing is ever sent. AF_UNIX SOCK_DGRAM on NBT_TAP_FD (19),
 * manager -> application only. A datagram is a 4-byte header, then its
 * payload:
 *
 *   version (1), kind, rule (its index in the policy), argument
 *
 *   STATE     argument NBT_TAP_ON (copies follow) or NBT_TAP_OFF (the
 *             interface is missing or cannot be watched); no payload
 *   DATAGRAM  argument 0; payload: source IPv4 address (4 bytes, network
 *             order), source port (2 bytes, big-endian), then the UDP
 *             datagram's payload, at most NBT_TAP_WIRE_BODY_MAX bytes
 *             (a `udp` rule)
 *   FRAME     argument 0; payload: the Ethernet frame of one TCP segment
 *             as captured, 14 to NBT_TAP_WIRE_FRAME_MAX bytes (a `tcp`
 *             rule)
 *
 * A copy the application is too slow to take is dropped. Allocation free. */
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define NBT_TAP_WIRE_VERSION 1u
#define NBT_TAP_WIRE_HEADER 4u
#define NBT_TAP_WIRE_BODY_MAX 1472u
#define NBT_TAP_WIRE_FRAME_MAX 2040u
#define NBT_TAP_WIRE_MAX (NBT_TAP_WIRE_HEADER + NBT_TAP_WIRE_FRAME_MAX)
#define NBT_TAP_RULES 4u
/* Kinds. */
#define NBT_TAP_STATE 0x81u
#define NBT_TAP_DATAGRAM 0x82u
#define NBT_TAP_FRAME 0x83u
/* STATE's argument. */
#define NBT_TAP_OFF 0u
#define NBT_TAP_ON 1u
typedef struct {
    uint8_t kind, rule, argument;
    uint8_t source[4];   /* DATAGRAM */
    uint16_t port;       /* DATAGRAM: the source port */
    const uint8_t *body; /* DATAGRAM's UDP payload or FRAME's frame, into the datagram */
    size_t size;         /* of body */
} nbt_tap_datagram;
/* The datagram's length, or -1 (invalid, or `capacity` too small). `source`
 * and `port` are DATAGRAM's (NULL and 0 otherwise), `body` DATAGRAM's or
 * FRAME's. */
int nbt_tap_wire_encode(uint8_t kind, uint8_t rule, uint8_t argument, const uint8_t source[4],
                        uint16_t port, const uint8_t *body, size_t size, uint8_t *out,
                        size_t capacity);
/* 0, or -1 for a datagram that breaks the rules above. */
int nbt_tap_wire_decode(const uint8_t *data, size_t size, nbt_tap_datagram *out);
#ifdef __cplusplus
}
#endif
#endif
