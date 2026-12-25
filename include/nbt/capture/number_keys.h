// SPDX-License-Identifier: MPL-2.0
/* The number keys (the centre stack's favourite keys) left to iDrive while an
 * application that declares `number-keys` is shown (docs/app-bridge.md,
 * "Number keys"): the note its host writes and the shim's choice per press. */
#ifndef NBT_CAPTURE_NUMBER_KEYS_H
#define NBT_CAPTURE_NUMBER_KEYS_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* "NBTKEYS1 <pid>\n". The holder's pid, or -1. */
int32_t nbt_number_keys_parse(const char *text, size_t size);
int32_t nbt_number_keys_read(const char *path);
/* Writes `pid`'s note. 0, or -1. */
int nbt_number_keys_write(const char *path, int32_t pid);
/* Removes the note if it is still `pid`'s. */
void nbt_number_keys_remove(const char *path, int32_t pid);

/* Who has the keys that are down: a press goes to one side to its end, or
 * iDrive would count a key without its release as held (and store a
 * favourite), and run one whose press it never saw. */
typedef enum {
    NBT_NUMBER_KEYS_UP = 0,
    NBT_NUMBER_KEYS_IDRIVE = 1,
    NBT_NUMBER_KEYS_APP = 2
} nbt_number_keys_owner;

/* One message while the manager captures: `down`, any key touched or pressed;
 * `handed`, an application leaves the keys to iDrive. 1: iDrive gets it. */
int nbt_number_keys_step(nbt_number_keys_owner *owner, int down, int handed);

#ifdef __cplusplus
}
#endif
#endif
