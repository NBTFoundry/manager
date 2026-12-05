// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_SPP_WIRE_H
#define NBT_SPP_WIRE_H
/* Bridge capability `spp` (bridge 1.21): the head unit's Bluetooth serial
 * links (/dev/btspp0-7, one per open SPP connection), opened by the manager
 * (docs/spp-bridge.md). AF_UNIX SOCK_DGRAM on NBT_SPP_FD (18). A datagram
 * is 4 bytes, without payload:
 *
 *   version (1), kind, node (0-7), argument
 *
 * application -> manager
 *   LIST    which links exist now; node and argument 0
 *   OPEN    open link `node` for reading and writing; argument 0
 * manager -> application
 *   NODES   argument: one bit per link that exists (bit n: /dev/btsppn);
 *           node 0
 *   OPENED  argument NBT_SPP_OK with the open link as the datagram's one
 *           descriptor (SCM_RIGHTS), or why not, without one
 *
 * The descriptor is the application's: reads, writes and close as the
 * device's own. Allocation free. */
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define NBT_SPP_WIRE_VERSION 1u
#define NBT_SPP_WIRE_SIZE 4u
#define NBT_SPP_NODES 8u
/* Kinds. */
#define NBT_SPP_LIST 0x01u
#define NBT_SPP_OPEN 0x02u
#define NBT_SPP_NODES_KIND 0x81u
#define NBT_SPP_OPENED 0x82u
/* OPENED's argument. */
#define NBT_SPP_OK 0u
#define NBT_SPP_ABSENT 1u    /* no such link now */
#define NBT_SPP_FAILED 2u    /* the link did not open */
#define NBT_SPP_MALFORMED 3u /* a malformed datagram */
typedef struct {
    uint8_t kind, node, argument;
} nbt_spp_datagram;
/* The datagram (always NBT_SPP_WIRE_SIZE bytes): its length, or -1 for an
 * invalid one or `capacity` too small. */
int nbt_spp_wire_encode(uint8_t kind, uint8_t node, uint8_t argument, uint8_t *out,
                        size_t capacity);
/* 0, or -1 for a datagram that breaks the rules above. */
int nbt_spp_wire_decode(const uint8_t *data, size_t size, nbt_spp_datagram *out);
#ifdef __cplusplus
}
#endif
#endif
