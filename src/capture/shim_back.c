// SPDX-License-Identifier: MPL-2.0
/* BACK and OPTION kept from iDrive while an application holds its screen:
 * nbt/capture/back.h. */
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
static nbt_capture_back_state g_back, g_option;
static nbt_capture_keys_layout g_layout;
static int g_have_layout = 0;
static uint64_t g_knob_until_ms = 0; /* the knob kept too (NBT_CAPTURE_KNOB_SYMBOL), 0 no */
static int g_option_on = 0;          /* the plugin asked for OPTION too (NBT_CAPTURE_KEYS_SYMBOL) */

#if !NBT_CAPTURE_OBSERVER
static int keep_keys(int keep, const nbt_capture_keys_layout *layout, int option, uint64_t *up_ms) {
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
    g_option_on = option;
    g_back.keep_until_ms = keep ? now_ms + NBT_CAPTURE_BACK_KEEP_MS : 0u;
    g_option.keep_until_ms = keep && option ? g_back.keep_until_ms : 0u;
    down = g_back.press_ms != 0u;
    if (up_ms) {
        *up_ms = g_back.up_ms;
    }
    pthread_mutex_unlock(&g_back_lock);
    return down;
}
#endif

__attribute__((visibility("default"))) int
nbt_capture_keep_keys(int keep, const nbt_capture_keys_layout *layout, uint64_t *up_ms) {
#if NBT_CAPTURE_OBSERVER
    (void)keep;
    (void)layout;
    if (up_ms) {
        *up_ms = 0;
    }
    return -1; /* records only: nothing is kept */
#else
    return keep_keys(keep, layout, 1, up_ms);
#endif
}

/* An older plugin: BACK alone, with its layout. */
__attribute__((visibility("default"))) int
nbt_capture_keep_back(int keep, const nbt_capture_back_layout *layout, uint64_t *up_ms) {
#if NBT_CAPTURE_OBSERVER
    (void)keep;
    (void)layout;
    if (up_ms) {
        *up_ms = 0;
    }
    return -1;
#else
    nbt_capture_keys_layout keys;
    if (layout) {
        keys.knob_instance = layout->knob_instance;
        keys.ccs_instance = layout->ccs_instance;
        keys.knob_back_slot = layout->knob_back_slot;
        keys.ccs_back_slot = layout->ccs_back_slot;
        keys.knob_option_slot = keys.ccs_option_slot = NBT_CCS_SLOTS;
    }
    return keep_keys(keep, layout ? &keys : NULL, 0, up_ms);
#endif
}

__attribute__((visibility("default"))) int nbt_capture_keep_knob(int keep) {
#if NBT_CAPTURE_OBSERVER
    (void)keep;
    return -1;
#else
    if (!nbt_shim_acts()) {
        return -1;
    }
    pthread_mutex_lock(&g_back_lock);
    g_knob_until_ms = keep ? nbt_shim_monotonic_ms() + NBT_CAPTURE_BACK_KEEP_MS : 0u;
    pthread_mutex_unlock(&g_back_lock);
    return 0;
#endif
}

/* The layout the plugin last gave, for the classifier (g_back_lock held). */
static void layout_control(nbt_capture_control *ctrl) {
    nbt_capture_back_layout back;
    if (g_have_layout) {
        back.knob_instance = g_layout.knob_instance;
        back.ccs_instance = g_layout.ccs_instance;
        back.knob_back_slot = g_layout.knob_back_slot;
        back.ccs_back_slot = g_layout.ccs_back_slot;
    }
    nbt_capture_back_control(g_have_layout ? &back : NULL, ctrl);
}

int nbt_shim_knob_hold(const nbt_dsi_c_stream *stream, uint64_t now_ms,
                       nbt_capture_packet *packet) {
    nbt_capture_control ctrl;
    int hold = 0;
    memset(packet, 0, sizeof(*packet));
    pthread_mutex_lock(&g_back_lock);
    if (g_knob_until_ms && now_ms < g_knob_until_ms) {
        layout_control(&ctrl);
        (void)nbt_capture_inspect_stream(stream, &ctrl, packet);
        hold = packet->is_candidate && packet->knob;
    }
    pthread_mutex_unlock(&g_back_lock);
    return hold;
}

int nbt_shim_back_hold(const nbt_dsi_c_stream *stream, uint64_t now_ms, nbt_capture_packet *packet,
                       int *step, nbt_capture_packet *option_packet, int *option_step) {
    nbt_capture_control ctrl;
    int hold = 0, option_hold = 0;
    memset(packet, 0, sizeof(*packet));
    memset(option_packet, 0, sizeof(*option_packet));
    *step = *option_step = NBT_CAPTURE_BACK_PASS;
    pthread_mutex_lock(&g_back_lock);
    if (g_back.keep_until_ms || g_back.press_ms) {
        layout_control(&ctrl);
        (void)nbt_capture_inspect_stream(stream, &ctrl, packet);
        *step = nbt_capture_back_step(&g_back, packet, now_ms, &hold);
    }
    /* Both look at every message: each follows its own key's release. */
    if ((g_option_on && g_option.keep_until_ms) || g_option.press_ms) {
        if (nbt_capture_option_control(g_have_layout ? &g_layout : NULL, &ctrl) == 0) {
            (void)nbt_capture_inspect_stream(stream, &ctrl, option_packet);
            *option_step = nbt_capture_back_step(&g_option, option_packet, now_ms, &option_hold);
        }
    }
    pthread_mutex_unlock(&g_back_lock);
    return hold || option_hold;
}

uint8_t nbt_shim_plain_keys(const nbt_dsi_c_stream *stream, nbt_capture_packet *packet) {
    nbt_capture_keys_layout layout = {0x03u, 0x01u, 1u, 1u, 2u, 2u};
    nbt_capture_back_layout back;
    nbt_capture_control ctrl;
    uint8_t option;
    pthread_mutex_lock(&g_back_lock);
    if (g_have_layout) {
        layout = g_layout;
    }
    pthread_mutex_unlock(&g_back_lock);
    back.knob_instance = layout.knob_instance;
    back.ccs_instance = layout.ccs_instance;
    back.knob_back_slot = layout.knob_back_slot;
    back.ccs_back_slot = layout.ccs_back_slot;
    nbt_capture_back_control(&back, &ctrl); /* its BACK slots are below NBT_CCS_SLOTS */
    (void)nbt_capture_inspect_stream(stream, &ctrl, packet);
    if (packet->fkt == 0x0C20u) { /* the older controller's keys */
        option = layout.ccs_option_slot;
        return (uint8_t)(1u << ctrl.ccs_back_slot | (option < NBT_CCS_SLOTS ? 1u << option : 0u));
    }
    option = layout.knob_option_slot;
    return (uint8_t)(1u << ctrl.knob_back_slot | (option < NBT_CCS_SLOTS ? 1u << option : 0u));
}
