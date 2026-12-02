// SPDX-License-Identifier: MPL-2.0
/* The capture shim's key for iDrive (nbt/capture/key.h): the exported request
 * and the delivery after a message for iDrive's MOST client. */
#ifndef NBT_CAPTURE_SHIM_KEY_H
#define NBT_CAPTURE_SHIM_KEY_H

#include "nbt/capture/protocol.h"

#include <stdint.h>

typedef void (*nbt_shim_forward_fn)(void *, void *);

/* What a call did, for the diagnostic ring (NBT_CAPTURE_DIAG_KEY). */
enum {
    NBT_SHIM_KEY_IDLE = 0,
    NBT_SHIM_KEY_PRESSED_OTHER = 1,      /* in another FBlock's envelope */
    NBT_SHIM_KEY_PRESSED_CONTROLLER = 2, /* in the controller's own */
    NBT_SHIM_KEY_RELEASED = 3,
    NBT_SHIM_KEY_DROPPED = 4 /* no envelope within NBT_CAPTURE_KEY_EXPIRY_MS */
};

/* After `stream` went to iDrive's MOST client (or was held): keeps its
 * envelope, and hands iDrive through `forward` the press or the release that
 * is due. Returns one of the values above; `instance` and `slot` name the key. */
int nbt_shim_key_after(void *client, const nbt_dsi_c_stream *stream, nbt_shim_forward_fn forward,
                       uint64_t now_ms, uint8_t *instance, uint8_t *slot);

#endif
