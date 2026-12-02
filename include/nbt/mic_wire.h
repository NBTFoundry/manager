// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_MIC_WIRE_H
#define NBT_MIC_WIRE_H
/* Bridge capability `mic` (bridge 1.16): the car's microphone, echo
 * cancelled, for the application on screen. AF_UNIX SOCK_DGRAM on
 * NBT_MIC_FD (13). The application asks for it with a 4-byte request (on or
 * off); the manager answers with a state whenever it changes and, while it is
 * on, sends what is recorded: mono S16LE samples at the state's rate after a
 * 12-byte little-endian header, at most NBT_MIC_WIRE_SAMPLES_MAX per
 * datagram. See docs/app-bridge.md. */
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define NBT_MIC_WIRE_REQUEST_SIZE 4u
#define NBT_MIC_WIRE_HEADER_SIZE 12u
#define NBT_MIC_WIRE_SAMPLES_MAX 2048u
#define NBT_MIC_WIRE_MAX (NBT_MIC_WIRE_HEADER_SIZE + 2u * NBT_MIC_WIRE_SAMPLES_MAX)
/* Why it is off. */
#define NBT_MIC_OFF_NOT_ASKED 0u   /* the application let it go (or never asked) */
#define NBT_MIC_OFF_NOT_SHOWN 1u   /* the application is not on screen */
#define NBT_MIC_OFF_UNAVAILABLE 2u /* nothing records: asked again every 5 s */
typedef struct {
    uint8_t on;        /* 1: it records; the samples are what it recorded */
    uint8_t reason;    /* off: NBT_MIC_OFF_* */
    uint16_t rate;     /* on: Hz (16000) */
    uint16_t samples;  /* after the header; 0 for a state alone */
    uint32_t sequence; /* +1 per datagram */
} nbt_mic_wire_header;
/* The request: its size, or -1. */
int nbt_mic_wire_request_encode(int on, uint8_t *out, size_t size);
/* 0 with *on, or -1. */
int nbt_mic_wire_request_decode(const uint8_t *data, size_t size, int *on);
/* The header's bytes (the samples follow, written by the caller): its size,
 * or -1. */
int nbt_mic_wire_encode(const nbt_mic_wire_header *header, uint8_t *out, size_t size);
/* The header of a datagram of `size` bytes, whose samples follow it: 0, or
 * -1 when malformed. */
int nbt_mic_wire_decode(const uint8_t *data, size_t size, nbt_mic_wire_header *out);
#ifdef __cplusplus
}
#endif
#endif
