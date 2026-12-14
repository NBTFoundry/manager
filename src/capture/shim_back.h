// SPDX-License-Identifier: MPL-2.0
/* The capture shim's BACK and OPTION keep (nbt/capture/back.h): the exported
 * requests the plugin renews, and the decision for each input message for
 * iDrive while the manager does not capture. */
#ifndef NBT_CAPTURE_SHIM_BACK_H
#define NBT_CAPTURE_SHIM_BACK_H

#include "nbt/capture/protocol.h"

#include <stdint.h>

/* Whether the shim acts in this process (iDrive's, or the self test's): shim.c. */
int nbt_shim_acts(void);
/* 1 when iDrive must not get `stream`; *packet as classified for BACK,
 * *option_packet for OPTION, *step and *option_step one of
 * NBT_CAPTURE_BACK_* for the diagnostic ring. */
int nbt_shim_back_hold(const nbt_dsi_c_stream *stream, uint64_t now_ms, nbt_capture_packet *packet,
                       int *step, nbt_capture_packet *option_packet, int *option_step);

#endif
