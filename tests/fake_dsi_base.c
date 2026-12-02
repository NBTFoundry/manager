// SPDX-License-Identifier: MPL-2.0
/* Mock libsys_dsi_base.gpp.so.4 exporting C DSIClientDataResponse for LD_PRELOAD tests. */
#include "nbt/capture/protocol.h"

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static pthread_mutex_t g_log_lock = PTHREAD_MUTEX_INITIALIZER;
static uint32_t g_forward_count = 0;
static unsigned char g_last[96];
static size_t g_last_length = 0;

void (*g_reenter_hook)(void *client, void *stream) = NULL;

__attribute__((visibility("default"))) void nbt_fake_dsi_base_reset(void) {
    pthread_mutex_lock(&g_log_lock);
    g_forward_count = 0;
    pthread_mutex_unlock(&g_log_lock);
}

__attribute__((visibility("default"))) uint32_t nbt_fake_dsi_base_count(void) {
    uint32_t v;
    pthread_mutex_lock(&g_log_lock);
    v = g_forward_count;
    pthread_mutex_unlock(&g_log_lock);
    return v;
}

/* The bytes the last forwarded stream had from its read position. */
__attribute__((visibility("default"))) size_t nbt_fake_dsi_base_last(unsigned char *out,
                                                                     size_t size) {
    size_t n;
    pthread_mutex_lock(&g_log_lock);
    n = g_last_length < size ? g_last_length : size;
    memcpy(out, g_last, n);
    pthread_mutex_unlock(&g_log_lock);
    return n;
}

__attribute__((visibility("default"))) void DSIClientDataResponse(void *client, void *stream) {
    const char *path = getenv("NBT_FAKE_DSI_BASE_LOG");
    const char *name = client ? ((const char *)client + 0x20) : "(null)";
    const nbt_dsi_c_stream *s = (const nbt_dsi_c_stream *)stream;
    pthread_mutex_lock(&g_log_lock);
    ++g_forward_count;
    g_last_length = 0;
    if (s && s->buffer && s->read_pos <= s->populated &&
        s->populated - s->read_pos <= sizeof(g_last)) {
        g_last_length = s->populated - s->read_pos;
        memcpy(g_last, s->buffer + s->read_pos, g_last_length);
    }
    if (path && path[0]) {
        FILE *f = fopen(path, "a");
        if (f) {
            fprintf(f, "FORWARD name=%s stream=%p\n", name, stream);
            fclose(f);
        }
    }
    pthread_mutex_unlock(&g_log_lock);
    if (g_reenter_hook) {
        void (*hook)(void *, void *) = g_reenter_hook;
        g_reenter_hook = NULL;
        hook(client, stream);
    }
}
