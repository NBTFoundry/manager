// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_STORAGE_CAR_IDENTITY_HPP
#define NBT_STORAGE_CAR_IDENTITY_HPP
#include "nbt/fs.h"
namespace nbt {
namespace storage {
/* Random installation identity. Preserves state/manager/car-id; never a VIN/MAC. */
bool carIdentity(nbt_fs *fs, char out[33]);
} // namespace storage
} // namespace nbt
#endif
