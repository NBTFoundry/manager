// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PLATFORM_BUILD_HPP
#define NBT_PLATFORM_BUILD_HPP

/* Which unit's code a build contains (nbt/platform/unit.hpp says which unit it
 * runs as, and every difference in what it does). Here only what another unit's build never
 * runs is left out. A host build contains all of it, for its tests.
 *   NBT_EVO_ONLY   the NBT EVO's car build: nothing of the units without a
 *                  capture shim
 *   NBT_WAL_CODE   the NBT's display (NVIDIA OpenKODE/WAL) and its DSI functions */
#if defined(__QNX__) && !defined(__X86__)
#define NBT_EVO_ONLY 1
#else
#define NBT_EVO_ONLY 0
#endif
#if NBT_EVO_ONLY || defined(NBT_ENTRYNAV2)
#define NBT_WAL_CODE 0
#else
#define NBT_WAL_CODE 1
#endif

/* iDrive's own surface on LayerManager's layer 0x80000000, as a number and as
 * LayerManagerControl takes it. */
#ifdef NBT_ENTRYNAV2
#define NBT_HMI_SURFACE 0
#define NBT_HMI_SURFACE_ID "0"
#define NBT_HMI_SURFACE_ORDER "0x0"
#else
#define NBT_HMI_SURFACE 256
#define NBT_HMI_SURFACE_ID "256"
#define NBT_HMI_SURFACE_ORDER "0x100"
#endif

#endif
