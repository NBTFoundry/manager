/* SPDX-License-Identifier: MPL-2.0 */
#ifndef NBT_ACCESSORY_WIRE_H
#define NBT_ACCESSORY_WIRE_H

/* Capability `accessory` (bridge 1.19, docs/accessory-bridge.md): frames on
 * the NBT_ACCESSORY_FD stream between an application and its host. A frame is
 * a 4-byte big-endian size, then that many bytes: version 1, kind, link,
 * argument, a 4-byte big-endian value and the body. Copied verbatim into the
 * SDK (its check-readers).
 *
 * A HELLO starts a session; another HELLO starts a new one (a restarted
 * process on the same stream). Its READY echoes the session, so the
 * application skips whatever came before it: the first 12 bytes of a READY
 * frame with its session, the reason aside, mark where its session begins. */

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NBT_ACCESSORY_WIRE_VERSION 1
#define NBT_ACCESSORY_HEADER 8
#define NBT_ACCESSORY_BODY_MAX 65536
#define NBT_ACCESSORY_FRAME_MAX (4 + NBT_ACCESSORY_HEADER + NBT_ACCESSORY_BODY_MAX)
#define NBT_ACCESSORY_LINKS 4
#define NBT_ACCESSORY_NO_LINK 0xff
#define NBT_ACCESSORY_KEY_MAX 31
#define NBT_ACCESSORY_FIELDS 6
#define NBT_ACCESSORY_FIELD_MAX 127

/* Application to host. */
#define NBT_ACCESSORY_HELLO 0x01   /* value: session; body: six NUL-ended strings (identity) */
#define NBT_ACCESSORY_SWITCH 0x02  /* value: time plugged in at least, ms */
#define NBT_ACCESSORY_OPEN 0x03    /* link; body: key */
#define NBT_ACCESSORY_RECEIVE 0x04 /* link */
#define NBT_ACCESSORY_WRITE 0x05   /* link; body: bytes */
#define NBT_ACCESSORY_ABORT 0x06   /* link */
#define NBT_ACCESSORY_CLOSE 0x07   /* link */
#define NBT_ACCESSORY_RESET 0x08   /* body: key */
/* Host to application. */
#define NBT_ACCESSORY_READY 0x81      /* argument: reason; value: session; body: flags */
#define NBT_ACCESSORY_SWITCHED 0x82   /* value: devices switched */
#define NBT_ACCESSORY_OPENED 0x83     /* link; argument: reason */
#define NBT_ACCESSORY_WRITTEN 0x85    /* link; argument: reason */
#define NBT_ACCESSORY_CLOSED 0x87     /* link */
#define NBT_ACCESSORY_RESET_DONE 0x88 /* argument: reason; body: key */
#define NBT_ACCESSORY_PLUGGED                                                                      \
    0x89 /* argument bit 0: present at start; value: vendor << 16 | product; body: key */
#define NBT_ACCESSORY_UNPLUGGED 0x8a /* body: key */
#define NBT_ACCESSORY_DATA 0x8b      /* link; value: sequence; body: bytes */
#define NBT_ACCESSORY_ENDED 0x8c     /* link; argument: reason; body: why (text) */

/* READY's flags (its one body byte). */
#define NBT_ACCESSORY_DRIVER_CLAIMED 0x01 /* iDrive's driver path claimed */

/* Reasons. */
#define NBT_ACCESSORY_OK 0
#define NBT_ACCESSORY_UNAVAILABLE 1 /* no USB host here */
#define NBT_ACCESSORY_MALFORMED 2
#define NBT_ACCESSORY_NO_DEVICE 3 /* not plugged in (any more) */
#define NBT_ACCESSORY_BUSY 4      /* the link or the device is in use, a write runs */
#define NBT_ACCESSORY_IO 5        /* a transfer failed */
#define NBT_ACCESSORY_NOT_OPEN 6
#define NBT_ACCESSORY_NO_HELLO 7

typedef struct {
    uint8_t kind, link, argument;
    uint32_t value;
    const uint8_t *body; /* into the decoded data */
    size_t size;
} nbt_accessory_frame;

/* The frame in `out`, its size prefix included: its length, or -1 (the
 * capacity is short, the body too long). */
int nbt_accessory_wire_encode(uint8_t kind, uint8_t link, uint8_t argument, uint32_t value,
                              const uint8_t *body, size_t size, uint8_t *out, size_t capacity);
/* What a frame's first 4 bytes announce follows them, or -1 when out of
 * bounds. */
long nbt_accessory_wire_size(const uint8_t head[4]);
/* What follows the size prefix: 0, or -1 when malformed (version, unknown
 * kind, a link a kind does not take, a body it does not take). */
int nbt_accessory_wire_decode(const uint8_t *data, size_t size, nbt_accessory_frame *out);
/* A HELLO body's six strings (pointers into `body`): 0, or -1. Each is at
 * most NBT_ACCESSORY_FIELD_MAX printable characters. */
int nbt_accessory_identity_parse(const uint8_t *body, size_t size,
                                 const char *fields[NBT_ACCESSORY_FIELDS]);
/* A key: 1 to NBT_ACCESSORY_KEY_MAX of [A-Za-z0-9._-]. 0, or -1. */
int nbt_accessory_key_check(const uint8_t *body, size_t size);

#ifdef __cplusplus
}
#endif

#endif
