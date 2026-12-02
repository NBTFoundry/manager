// SPDX-License-Identifier: MPL-2.0
/* One controller key for iDrive (nbt/capture/key.h, docs/input-capture.md "A key
 * for iDrive"). The plugin asks from iDrive's HMI thread; the key goes on the
 * DSI thread, right after a message for iDrive's MOST client, in a copy of that
 * message's stream pointing at the key's bytes: iDrive reads it as it reads
 * the controller's. The press as 0xC47 then 0xC4F, as the controller sends
 * them; the release likewise, 100 ms or more later. */
#include "shim_key.h"

#include "nbt/capture/key.h"
#include "shim_env.h"

#include <pthread.h>
#include <string.h>

#ifndef NBT_CAPTURE_OBSERVER
#define NBT_CAPTURE_OBSERVER 1
#endif

enum { KEY_IDLE = 0, KEY_PRESS_DUE = 1, KEY_RELEASE_DUE = 2 };

static pthread_mutex_t g_key_lock = PTHREAD_MUTEX_INITIALIZER;
static nbt_capture_key_template g_envelope;
static int g_key = KEY_IDLE;
static uint8_t g_instance = 0, g_slot = 0;
static uint64_t g_since = 0;

__attribute__((visibility("default"))) int nbt_capture_press_key(unsigned instance, unsigned slot) {
    int rc = -1;
    if (NBT_CAPTURE_OBSERVER || !nbt_shim_is_hmi_process() || instance == 0u || instance > 0xFFu ||
        slot >= NBT_CCS_SLOTS) {
        return -1;
    }
    pthread_mutex_lock(&g_key_lock);
    if (g_key == KEY_IDLE) {
        g_key = KEY_PRESS_DUE;
        g_instance = (uint8_t)instance;
        g_slot = (uint8_t)slot;
        g_since = nbt_shim_monotonic_ms();
        rc = 0;
    }
    pthread_mutex_unlock(&g_key_lock);
    return rc;
}

/* The stream iDrive is given: the real one's fields (complete, already
 * answered), reading `bytes` from the start. */
static void hand(void *client, const nbt_dsi_c_stream *real, nbt_shim_forward_fn forward,
                 const unsigned char *bytes, size_t length) {
    union {
        nbt_dsi_c_stream view;
        unsigned char raw[64]; /* libsys_dsi_base's struct (DSIOpen) */
    } copy;
    typedef char view_fits[sizeof(nbt_dsi_c_stream) <= 64u ? 1 : -1];
    (void)sizeof(view_fits);
    memcpy(copy.raw, real, sizeof(copy.raw));
    copy.view.capacity = (uint32_t)length;
    copy.view.populated = (uint32_t)length;
    copy.view.read_pos = 0;
    copy.view.buffer = bytes;
    copy.view.error_flag = 0;
    forward(client, &copy.view);
}

int nbt_shim_key_after(void *client, const nbt_dsi_c_stream *stream, nbt_shim_forward_fn forward,
                       uint64_t now_ms, uint8_t *instance, uint8_t *slot) {
    unsigned char keys[2][NBT_CAPTURE_KEY_MESSAGE_MAX];
    size_t lengths[2] = {0, 0};
    int done = NBT_SHIM_KEY_IDLE;
    if (!stream || !forward) {
        return done;
    }
    pthread_mutex_lock(&g_key_lock);
    if (stream->error_flag == 0u && (stream->flags & 1u) == 0u && stream->buffer &&
        stream->read_pos <= stream->populated && stream->populated <= stream->capacity) {
        (void)nbt_capture_key_learn(&g_envelope, stream->buffer + stream->read_pos,
                                    stream->populated - stream->read_pos);
    }
    if (g_key == KEY_PRESS_DUE && g_envelope.kind != NBT_CAPTURE_KEY_NONE) {
        done = g_envelope.kind == NBT_CAPTURE_KEY_CONTROLLER ? NBT_SHIM_KEY_PRESSED_CONTROLLER
                                                             : NBT_SHIM_KEY_PRESSED_OTHER;
        g_key = KEY_RELEASE_DUE;
        g_since = now_ms;
    } else if (g_key == KEY_PRESS_DUE &&
               (now_ms < g_since || now_ms - g_since >= NBT_CAPTURE_KEY_EXPIRY_MS)) {
        done = NBT_SHIM_KEY_DROPPED;
        g_key = KEY_IDLE;
    } else if (g_key == KEY_RELEASE_DUE &&
               (now_ms < g_since || now_ms - g_since >= NBT_CAPTURE_KEY_RELEASE_MS)) {
        done = NBT_SHIM_KEY_RELEASED;
        g_key = KEY_IDLE;
    }
    if (done != NBT_SHIM_KEY_IDLE && done != NBT_SHIM_KEY_DROPPED) {
        const int down = done != NBT_SHIM_KEY_RELEASED;
        lengths[0] = nbt_capture_key_message(&g_envelope, g_instance, 0x0C47u, g_slot, down,
                                             keys[0], sizeof(keys[0]));
        lengths[1] = nbt_capture_key_message(&g_envelope, g_instance, 0x0C4Fu, g_slot, down,
                                             keys[1], sizeof(keys[1]));
    }
    *instance = g_instance;
    *slot = g_slot;
    pthread_mutex_unlock(&g_key_lock);
    for (int i = 0; i < 2; ++i) {
        if (lengths[i]) {
            hand(client, stream, forward, keys[i], lengths[i]);
        }
    }
    return done;
}
