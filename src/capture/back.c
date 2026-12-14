// SPDX-License-Identifier: MPL-2.0
/* BACK kept from iDrive while an application holds its screen: nbt/capture/back.h. */
#include "nbt/capture/back.h"

#include <string.h>

void nbt_capture_back_control(const nbt_capture_back_layout *layout, nbt_capture_control *out) {
    memset(out, 0, sizeof(*out));
    out->knob_instance = layout ? layout->knob_instance : 0x03u;
    out->ccs_instance = layout ? layout->ccs_instance : 0x01u;
    out->knob_back_slot =
        layout && layout->knob_back_slot < NBT_CCS_SLOTS ? layout->knob_back_slot : 1u;
    out->ccs_back_slot =
        layout && layout->ccs_back_slot < NBT_CCS_SLOTS ? layout->ccs_back_slot : 1u;
    out->instances[out->instance_count++] = out->knob_instance;
    if (out->ccs_instance != out->knob_instance) {
        out->instances[out->instance_count++] = out->ccs_instance;
    }
}

int nbt_capture_option_control(const nbt_capture_keys_layout *layout, nbt_capture_control *out) {
    nbt_capture_back_layout back = {0x03u, 0x01u, 2u, 2u};
    if (layout) {
        if (layout->knob_option_slot >= NBT_CCS_SLOTS && layout->ccs_option_slot >= NBT_CCS_SLOTS) {
            memset(out, 0, sizeof(*out));
            return -1;
        }
        back.knob_instance = layout->knob_instance;
        back.ccs_instance = layout->ccs_instance;
        back.knob_back_slot = layout->knob_option_slot;
        back.ccs_back_slot = layout->ccs_option_slot;
    }
    nbt_capture_back_control(&back, out);
    /* A controller without an OPTION slot: an instance no message has. */
    if (layout && layout->knob_option_slot >= NBT_CCS_SLOTS) {
        out->knob_instance = 0u;
    }
    if (layout && layout->ccs_option_slot >= NBT_CCS_SLOTS) {
        out->ccs_instance = 0u;
    }
    return 0;
}

static int keeping(const nbt_capture_back_state *s, uint64_t now) {
    return s->keep_until_ms != 0 && now < s->keep_until_ms;
}

int nbt_capture_back_step(nbt_capture_back_state *s, const nbt_capture_packet *p, uint64_t now,
                          int *hold) {
    *hold = 0;
    if (s->press_ms && !keeping(s, now) &&
        (now < s->press_ms || now - s->press_ms >= NBT_CAPTURE_BACK_LATCH_MS)) {
        s->press_ms = 0; /* its release never came */
    }
    if (!p || !p->is_candidate || !p->has_hard_back) {
        return NBT_CAPTURE_BACK_PASS;
    }
    if (p->hard_back_held) {
        if (s->press_ms) {
            *hold = 1;
            return NBT_CAPTURE_BACK_HELD;
        }
        if (!keeping(s, now)) {
            return NBT_CAPTURE_BACK_PASS;
        }
        s->press_ms = now ? now : 1u;
        *hold = 1;
        return NBT_CAPTURE_BACK_KEPT;
    }
    if (!s->press_ms) {
        return NBT_CAPTURE_BACK_PASS;
    }
    s->press_ms = 0;
    s->up_ms = now ? now : 1u;
    *hold = p->fkt == 0x0C20u;
    return NBT_CAPTURE_BACK_RELEASED;
}
