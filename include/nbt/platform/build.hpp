// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PLATFORM_BUILD_HPP
#define NBT_PLATFORM_BUILD_HPP

/* Which unit's code a build contains (nbt/platform/unit.hpp says which unit it
 * runs as). A host build contains all of it, for its tests.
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

#endif
