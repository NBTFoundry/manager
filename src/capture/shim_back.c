// SPDX-License-Identifier: MPL-2.0
/* BACK kept from iDrive while an application holds its screen: nbt/capture/back.h. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "shim_back.h"

#include "nbt/capture/back.h"
#include "nbt/capture/classifier.h"
#include "shim_env.h"

#include <pthread.h>
#include <string.h>

#ifndef NBT_CAPTURE_OBSERVER
#define NBT_CAPTURE_OBSERVER 1
#endif

static pthread_mutex_t g_back_lock = PTHREAD_MUTEX_INITIALIZER;
static nbt_capture_back_state g_back;
static nbt_capture_back_layout g_layout;
static int g_have_layout = 0;

__attribute__((visibility("default"))) int
nbt_capture_keep_back(int keep, const nbt_capture_back_layout *layout, uint64_t *up_ms) {
#if NBT_CAPTURE_OBSERVER
    (void)keep;
    (void)layout;
    if (up_ms) {
        *up_ms = 0;
    }
    return -1; /* records only: nothing is kept */
#else
    uint64_t now_ms;
    int down;
    if (!nbt_shim_acts()) {
        if (up_ms) {
            *up_ms = 0;
        }
        return -1; /* another process: everything goes through */
    }
    now_ms = nbt_shim_monotonic_ms();
    pthread_mutex_lock(&g_back_lock);
    if (layout) {
        g_layout = *layout;
        g_have_layout = 1;
    }
    g_back.keep_until_ms = keep ? now_ms + NBT_CAPTURE_BACK_KEEP_MS : 0u;
    down = g_back.press_ms != 0u;
    if (up_ms) {
        *up_ms = g_back.up_ms;
    }
    pthread_mutex_unlock(&g_back_lock);
    return down;
#endif
}

int nbt_shim_back_hold(const nbt_dsi_c_stream *stream, uint64_t now_ms, nbt_capture_packet *packet,
                       int *step) {
    nbt_capture_control ctrl;
    int hold = 0;
    memset(packet, 0, sizeof(*packet));
    *step = NBT_CAPTURE_BACK_PASS;
    pthread_mutex_lock(&g_back_lock);
    if (g_back.keep_until_ms || g_back.press_ms) {
        nbt_capture_back_control(g_have_layout ? &g_layout : NULL, &ctrl);
        (void)nbt_capture_inspect_stream(stream, &ctrl, packet);
        *step = nbt_capture_back_step(&g_back, packet, now_ms, &hold);
    }
    pthread_mutex_unlock(&g_back_lock);
    return hold;
}
