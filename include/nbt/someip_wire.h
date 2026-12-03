// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_SOMEIP_WIRE_H
#define NBT_SOMEIP_WIRE_H
/* Bridge capability `someip` (bridge 1.18): an application's SOME/IP
 * connections to the car's control units on its Ethernet, made and checked by
 * the manager (docs/someip-bridge.md). AF_UNIX SOCK_DGRAM on NBT_SOMEIP_FD
 * (14). A datagram is a 4-byte header, then its payload:
 *
 *   version (1), kind, link (0-7), argument
 *
 * application -> manager
 *   OPEN    connect link to a unit; payload its name ("kombi"), argument 0
 *   SEND    one whole SOME/IP message on the link, argument 0; sent once the
 *           link is connected (it may follow OPEN at once)
 *   CLOSE   no payload, argument 0
 * manager -> application
 *   OPENED  argument NBT_SOMEIP_OK, or why not; payload empty or an errno
 *           (u32 big-endian)
 *   RECV    one whole SOME/IP message from the unit, argument 0
 *   CLOSED  the link ended; argument why, payload as OPENED's
 *
 * A SOME/IP message: service, method (u16 BE each), length (u32 BE: the
 * bytes after it, 8 or more), client, session (u16 BE), protocol version (1),
 * interface version, message type, return code, then its body. */
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define NBT_SOMEIP_WIRE_VERSION 1u
#define NBT_SOMEIP_WIRE_HEADER 4u
#define NBT_SOMEIP_MESSAGE_HEADER 16u
#define NBT_SOMEIP_MESSAGE_MAX 8192u /* a whole message, its header included */
#define NBT_SOMEIP_WIRE_MAX (NBT_SOMEIP_WIRE_HEADER + NBT_SOMEIP_MESSAGE_MAX)
#define NBT_SOMEIP_LINKS 8u
#define NBT_SOMEIP_UNIT_NAME_MAX 16u
/* Kinds. */
#define NBT_SOMEIP_OPEN 0x01u
#define NBT_SOMEIP_SEND 0x02u
#define NBT_SOMEIP_CLOSE 0x03u
#define NBT_SOMEIP_OPENED 0x81u
#define NBT_SOMEIP_RECV 0x82u
#define NBT_SOMEIP_CLOSED 0x83u
/* Why a link did not open, or ended. */
#define NBT_SOMEIP_OK 0u
#define NBT_SOMEIP_UNDECLARED 1u  /* the unit is not in the signed policy, or unknown */
#define NBT_SOMEIP_UNREACHABLE 2u /* no connection (errno in the payload) */
#define NBT_SOMEIP_BUSY 3u        /* the link is already open */
#define NBT_SOMEIP_ENDED 4u       /* the unit closed the connection, or it failed */
#define NBT_SOMEIP_REFUSED 5u     /* a message outside the signed policy: not sent */
#define NBT_SOMEIP_MALFORMED 6u   /* a malformed datagram or message from either side */
#define NBT_SOMEIP_FULL 7u        /* more queued for the unit than the manager holds */
/* Message types the application may send: a request, with or without an
 * answer. */
#define NBT_SOMEIP_TYPE_REQUEST 0x00u
#define NBT_SOMEIP_TYPE_REQUEST_NO_RETURN 0x01u
typedef struct {
    uint8_t kind;
    uint8_t link;
    uint8_t argument;
    const uint8_t *payload; /* points into the datagram */
    size_t size;
} nbt_someip_datagram;
typedef struct {
    uint16_t service, method;
    uint32_t length; /* the bytes after the length field */
    uint16_t client, session;
    uint8_t protocol, interface, type, code;
} nbt_someip_header;
/* The datagram's length, or -1 (an invalid datagram, or `capacity` too small). */
int nbt_someip_wire_encode(uint8_t kind, uint8_t link, uint8_t argument, const uint8_t *payload,
                           size_t size, uint8_t *out, size_t capacity);
/* 0, or -1 for a datagram that breaks the rules above. */
int nbt_someip_wire_decode(const uint8_t *data, size_t size, nbt_someip_datagram *out);
/* A whole message's size from its first 8 bytes (8 + the length field), or 0
 * when it cannot be one (shorter than its header, or above
 * NBT_SOMEIP_MESSAGE_MAX). */
size_t nbt_someip_message_size(const uint8_t *data, size_t size);
/* 0 when `data` is exactly one whole message (*out its header), else -1. */
int nbt_someip_message_parse(const uint8_t *data, size_t size, nbt_someip_header *out);
#ifdef __cplusplus
}
#endif
#endif
