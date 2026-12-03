// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_DSI_WIRE_H
#define NBT_DSI_WIRE_H
/* Bridge capability `dsi` (bridge 1.19): an application's clients of iDrive
 * DSI services (Bluetooth and others), held by the manager, which lets out
 * only the requests and notifications its signed policy names
 * (docs/dsi-bridge.md). AF_UNIX SOCK_DGRAM on NBT_DSI_FD (15). A datagram is a
 * 4-byte header, then its payload:
 *
 *   version (1), kind, client (0-7), argument
 *
 * application -> manager
 *   OPEN      client opens `<role>.<interface>`, its payload; argument 0
 *   REQUEST   id (u32 big-endian), then the request's bytes; argument 0
 *   NOTIFY    asks for the notification whose id (u32 BE) is the payload;
 *             argument 0
 *   CLOSE     no payload, argument 0: nothing more reaches the client
 * manager -> application
 *   OPENED    argument NBT_DSI_OK or why not, no payload
 *   ATTACHED  the service is there: requests and notifications go out now
 *             (after OPENED, and again after each DETACHED); no payload
 *   DETACHED  the service went away; no payload
 *   DATA      type, id, sequence (u32 BE each), then the message's bytes, as
 *             the service sent them
 *   REFUSED   a request or notification not sent: argument why, payload its
 *             id (u32 BE), or empty for a malformed datagram
 *
 * Payloads (a message's bytes) at most NBT_DSI_WIRE_BODY_MAX. */
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define NBT_DSI_WIRE_VERSION 1u
#define NBT_DSI_WIRE_HEADER 4u
#define NBT_DSI_WIRE_BODY_MAX 8192u
#define NBT_DSI_WIRE_MAX (NBT_DSI_WIRE_HEADER + 12u + NBT_DSI_WIRE_BODY_MAX)
#define NBT_DSI_CLIENTS 8u
#define NBT_DSI_WIRE_NAME_MAX 81u /* role.interface */
/* Kinds. */
#define NBT_DSI_OPEN 0x01u
#define NBT_DSI_REQUEST 0x02u
#define NBT_DSI_NOTIFY 0x03u
#define NBT_DSI_CLOSE 0x04u
#define NBT_DSI_OPENED 0x81u
#define NBT_DSI_ATTACHED 0x82u
#define NBT_DSI_DETACHED 0x83u
#define NBT_DSI_DATA 0x84u
#define NBT_DSI_REFUSED 0x85u
/* Why a client did not open, or a request or notification was not sent. */
#define NBT_DSI_OK 0u
#define NBT_DSI_UNDECLARED 1u  /* the service is not in the signed policy */
#define NBT_DSI_UNAVAILABLE 2u /* no client of it here, or not attached now */
#define NBT_DSI_BUSY 3u        /* the client or the service is open already */
#define NBT_DSI_MALFORMED 4u   /* a malformed datagram */
#define NBT_DSI_NO_REQUEST 5u  /* a request outside the policy */
#define NBT_DSI_NO_NOTIFY 6u   /* a notification outside the policy */
#define NBT_DSI_NOT_OPEN 7u    /* the client is not open */
typedef struct {
    uint8_t kind;
    uint8_t client;
    uint8_t argument;
    uint32_t id;             /* REQUEST, NOTIFY, DATA, REFUSED with a payload */
    uint32_t type, sequence; /* DATA */
    const uint8_t *body;     /* OPEN's name, REQUEST's and DATA's bytes; into the datagram */
    size_t size;             /* of body */
} nbt_dsi_datagram;
/* The datagram's length, or -1 (an invalid datagram, or `capacity` too
 * small). `id`, `type` and `sequence` are used where the kind has them;
 * `body` is OPEN's name or REQUEST's or DATA's bytes. */
int nbt_dsi_wire_encode(uint8_t kind, uint8_t client, uint8_t argument, uint32_t id, uint32_t type,
                        uint32_t sequence, const uint8_t *body, size_t size, uint8_t *out,
                        size_t capacity);
/* 0, or -1 for a datagram that breaks the rules above. */
int nbt_dsi_wire_decode(const uint8_t *data, size_t size, nbt_dsi_datagram *out);
#ifdef __cplusplus
}
#endif
#endif
