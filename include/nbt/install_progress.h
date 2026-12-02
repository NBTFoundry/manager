// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_INSTALL_PROGRESS_H
#define NBT_INSTALL_PROGRESS_H

#include <stdint.h>

/* The steps of an install from a phone, as the car's install screen shows
 * them (PROTOCOL.md "Install progress"): the upload, the executable written
 * out of the package (decompressed, or copied as it is), put in its place,
 * then run until healthy. Shared by the worker's threads. */
#define NBT_STEP_NONE 0u
#define NBT_STEP_DOWNLOAD 1u
#define NBT_STEP_DECOMPRESS 2u
#define NBT_STEP_MOVE 3u
#define NBT_STEP_TEST 4u
#define NBT_STEPS 4u

#ifdef __cplusplus
extern "C" {
#endif

/* Starts `step` with `total` units (bytes, or 0 when it has none), none done. */
void nbt_install_step(unsigned step, uint64_t total);
/* How many units of the step are done. */
void nbt_install_step_done(uint64_t done);
/* nbt_install_step_done as a progress callback (nbt_package_copy_payload). */
void nbt_install_progress(void *context, uint64_t done);
/* The step under way and its percentage (0-100). */
void nbt_install_step_read(unsigned *step, unsigned *percent);

#ifdef __cplusplus
}
#endif

#endif
