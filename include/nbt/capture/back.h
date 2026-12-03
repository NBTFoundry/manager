// SPDX-License-Identifier: MPL-2.0
/* BACK kept from iDrive while an application holds its screen (bridge
 * capability `hold`): the application has the controller's keys from the
 * manager, and iDrive, seeing BACK, would leave the blank state, or open its
 * own bar on a long press. The plugin, loaded into iDrive like the shim,
 * renews the keep on each poll through the shim's exported
 * NBT_CAPTURE_BACK_SYMBOL, and learns from it whether BACK was down when the
 * application let go: then the manager opens (docs/input-capture.md, "BACK
 * while an application holds iDrive"). Pure decisions here; host-tested. */
#ifndef NBT_CAPTURE_BACK_H
#define NBT_CAPTURE_BACK_H

#include "nbt/capture/protocol.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NBT_CAPTURE_BACK_SYMBOL "nbt_capture_keep_back"
/* A keep not renewed in this long ends (the plugin renews it each second). */
#define NBT_CAPTURE_BACK_KEEP_MS 3000u
/* A press kept stays kept after the keep ends, until its release; one whose
 * release never came (a lost link) is let go this long after it. */
#define NBT_CAPTURE_BACK_LATCH_MS 30000u

/* The controller's layout, as manager/controller.conf gives it (nbt/ccs.h). */
typedef struct {
    uint8_t knob_instance, ccs_instance, knob_back_slot, ccs_back_slot;
} nbt_capture_back_layout;

/* keep: 1 keeps BACK from iDrive for NBT_CAPTURE_BACK_KEEP_MS from now, 0
 * ends the keep; layout: NULL leaves the last one (the defaults at first).
 * Returns 1 while a press it kept is down, else 0, with *up_ms (when not
 * NULL) the monotonic milliseconds of the last kept press's release, 0 for
 * none; -1 from the observer build, which keeps nothing. */
typedef int (*nbt_capture_keep_back_fn)(int keep, const nbt_capture_back_layout *layout,
                                        uint64_t *up_ms);

typedef struct {
    uint64_t keep_until_ms; /* 0: no keep */
    uint64_t press_ms;      /* a press kept and not yet released, else 0 */
    uint64_t up_ms;         /* the last kept press's release, else 0 */
} nbt_capture_back_state;

enum {
    NBT_CAPTURE_BACK_PASS = 0,    /* not BACK, or not kept: to iDrive */
    NBT_CAPTURE_BACK_KEPT = 1,    /* a press, held */
    NBT_CAPTURE_BACK_HELD = 2,    /* the kept press, again: held */
    NBT_CAPTURE_BACK_RELEASED = 3 /* the kept press's release */
};

/* The packet's BACK as the controller layout gives it: `layout` NULL, the
 * defaults (knob 03, older controller 01, slot 1 on both). */
void nbt_capture_back_control(const nbt_capture_back_layout *layout, nbt_capture_control *out);
/* One message for iDrive, classified (nbt/capture/classifier.h) while the
 * manager does not capture: one of the values above, and *hold 1 when iDrive
 * must not get it. The knob's release goes through: it is the whole key
 * state, with BACK up as iDrive last saw it; the older controller's is an
 * event of its own, which without its press could act in iDrive. */
int nbt_capture_back_step(nbt_capture_back_state *state, const nbt_capture_packet *packet,
                          uint64_t now_ms, int *hold);

#ifdef __cplusplus
}
#endif
#endif
