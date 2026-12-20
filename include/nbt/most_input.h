// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_MOST_INPUT_H
#define NBT_MOST_INPUT_H

/* iDrive controller input over MOST. Loads the head unit's DSI library at run
 * time, registers with MOSTSubSystem.DSYSMOSTServer as a MOST client and device
 * controller, and decodes controller status messages on the library's
 * connection thread. The ABI used here is reconstructed and unverified on the
 * target; see docs/controller-input.md. */

#include "nbt/ccs.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Starts the client once per process. `library` NULL selects the target paths.
 * Returns a non-blocking descriptor that yields one byte (an nbt_input value)
 * per input, or -1. Input is dropped if the reader falls behind. */
int nbt_most_input_start(const char *library, const nbt_ccs_config *config);
/* Hands the controllers back before the process exits, when the config's
 * `release` is set: the library's thread sends request 0x5 for the registered
 * instances at its next callback and stops delivering input. Waits at most
 * `timeout_ms`. Returns 1 once done (sent, or nothing was registered), 0 when
 * release is off or the client never started, and -1 on timeout. */
int nbt_most_input_stop(unsigned timeout_ms);
/* Non-zero while the controller BACK key (or left tilt) is currently held. */
int nbt_most_input_back_held(void);
/* Non-zero while a hard BACK button slot is currently held (excludes left tilt). */
int nbt_most_input_back_key_held(void);
/* Writes the last controller messages received (raw, oldest first) to the
 * debug log and forgets them (nbt/most/input_trace.hpp). */
void nbt_most_input_log_recent(const char *why);
/* Non-blocking descriptor woken with one byte when AudioMaster 0x20/0x0C08
 * reports a volume change, or -1 if unavailable. */
int nbt_most_input_volume_fd(void);
/* Latest volume percentage (0..100) and monotonic change sequence; returns 1
 * once a volume message has arrived, 0 before any is seen. */
int nbt_most_input_volume(int *percent, uint32_t *sequence);

/* The latest volume level and what came with it, to tell a change the driver
 * made from iDrive's own around an announcement (nbt/most/volume.hpp,
 * VolumeWatch). Times are on the monotonic clock (core::monotonicMs). */
typedef struct nbt_most_volume {
    int percent;        /* 0..100 */
    uint32_t sequence;  /* one more for each level received */
    uint64_t level_ms;  /* when the latest level came */
    uint64_t key_ms;    /* the last volume key pressed (steering wheel, console); 0: none */
    uint64_t source_ms; /* the last change of ConnectionMaster's table; 0: none */
    int other_source;   /* its floor differs from the level before: another source's volume */
    int resend;         /* the same level, floor and maximum as the level before */
} nbt_most_volume;
/* Fills `volume`; returns 1 once a volume message has arrived, else 0. */
int nbt_most_input_volume_state(nbt_most_volume *volume);

#ifdef __cplusplus
}
#endif
#endif
