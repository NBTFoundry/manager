// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_GAMEPAD_WIRE_H
#define NBT_GAMEPAD_WIRE_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* AF_UNIX SOCK_DGRAM; exactly one 24-byte little-endian state per datagram. */
#define NBT_GAMEPAD_WIRE_SIZE 24u
#define NBT_GAMEPAD_SOUTH (1u << 0)
#define NBT_GAMEPAD_EAST (1u << 1)
#define NBT_GAMEPAD_WEST (1u << 2)
#define NBT_GAMEPAD_NORTH (1u << 3)
#define NBT_GAMEPAD_LB (1u << 4)
#define NBT_GAMEPAD_RB (1u << 5)
#define NBT_GAMEPAD_VIEW (1u << 6)
#define NBT_GAMEPAD_MENU (1u << 7)
#define NBT_GAMEPAD_LS (1u << 8)
#define NBT_GAMEPAD_RS (1u << 9)
#define NBT_GAMEPAD_GUIDE (1u << 10)
#define NBT_GAMEPAD_UP (1u << 11)
#define NBT_GAMEPAD_DOWN (1u << 12)
#define NBT_GAMEPAD_LEFT (1u << 13)
#define NBT_GAMEPAD_RIGHT (1u << 14)
#define NBT_GAMEPAD_BUTTONS 0x7fffu
/* The pad's family (byte 3, bridge 1.5): 0 when unknown or disconnected, and
 * always 0 for applications declaring a bridge older than 1.5, whose readers
 * reject anything else there. */
#define NBT_GAMEPAD_FAMILY_UNKNOWN 0u
#define NBT_GAMEPAD_FAMILY_XBOX 1u
#define NBT_GAMEPAD_FAMILY_DUALSHOCK4 2u
#define NBT_GAMEPAD_FAMILY_DUALSENSE 3u
#define NBT_GAMEPAD_FAMILY_MAX 3u
/* Pads on one descriptor (bridge 1.23): byte 1 numbers the pad, 1 or 2.
 * Applications declaring an older bridge get only the first pad, whose
 * byte 1 is 1 as before; their readers reject any other. */
#define NBT_GAMEPAD_PADS 2u
typedef struct {
    uint32_t sequence, buttons;
    int16_t lx, ly, rx, ry; /* positive right/up, -32768..32767 */
    uint16_t lt, rt;        /* 0..65535 */
    uint8_t connected;
    uint8_t family; /* NBT_GAMEPAD_FAMILY_*; 0 unless connected */
    uint8_t pad;    /* 0: the first pad, 1: the second; below NBT_GAMEPAD_PADS */
} nbt_gamepad_wire_state;
int nbt_gamepad_wire_encode(const nbt_gamepad_wire_state *state, uint8_t *out, size_t size);
int nbt_gamepad_wire_decode(const uint8_t *data, size_t size, nbt_gamepad_wire_state *out);
/* Rescaled signed deadzone; uses widened arithmetic at -32768. */
int nbt_gamepad_axis(int value, unsigned deadzone);
#ifdef __cplusplus
}
#endif
#endif
