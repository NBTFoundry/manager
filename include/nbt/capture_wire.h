// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_CAPTURE_WIRE_H
#define NBT_CAPTURE_WIRE_H
/* Bridge capability `capture` (bridge 1.22, with `panel`): copies of iDrive's
 * favourites bar, the top band of its surface 256, and the visibility of the
 * application's bar surface (docs/capture-bridge.md). AF_UNIX SOCK_DGRAM on
 * NBT_CAPTURE_FD (20). A datagram is 4 bytes, without payload:
 *
 *   version (1), kind, argument, 0
 *
 * application -> manager
 *   COPY     a copy of the band now; argument 0
 *   BAR      argument 1 shows the bar surface, 0 hides it
 * manager -> application
 *   COPIED   argument NBT_CAPTURE_OK with the copy as the datagram's one
 *            descriptor (SCM_RIGHTS), or why not, without one
 *   BAR_SET  argument NBT_CAPTURE_OK, or why not
 *
 * The copy is a read-only file: a panel-sized BMP as LayerManager writes it,
 * the band's rows as iDrive drew them and every other row zero. The
 * descriptor is the application's to read and close. Allocation free. */
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define NBT_CAPTURE_WIRE_VERSION 1u
#define NBT_CAPTURE_WIRE_SIZE 4u
/* Kinds. */
#define NBT_CAPTURE_COPY 0x01u
#define NBT_CAPTURE_BAR 0x02u
#define NBT_CAPTURE_COPIED 0x81u
#define NBT_CAPTURE_BAR_SET 0x82u
/* COPIED's and BAR_SET's argument. */
#define NBT_CAPTURE_OK 0u
#define NBT_CAPTURE_UNAVAILABLE 1u /* no panel, no window on the bar, or no copy */
#define NBT_CAPTURE_FAILED 2u      /* LayerManager did not take the change */
#define NBT_CAPTURE_MALFORMED 3u   /* a malformed datagram */
/* The band's rows out of a panel `height` rows high, from the top: iDrive's
 * favourites bar, 64 of every 540 rows (rounded), at least 1. */
int nbt_capture_band_rows(int height);
typedef struct {
    uint8_t kind, argument;
} nbt_capture_datagram;
/* The datagram (always NBT_CAPTURE_WIRE_SIZE bytes): its length, or -1 for an
 * invalid one or `capacity` too small. */
int nbt_capture_wire_encode(uint8_t kind, uint8_t argument, uint8_t *out, size_t capacity);
/* 0, or -1 for a datagram that breaks the rules above. */
int nbt_capture_wire_decode(const uint8_t *data, size_t size, nbt_capture_datagram *out);
#ifdef __cplusplus
}
#endif
#endif
