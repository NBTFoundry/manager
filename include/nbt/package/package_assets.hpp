// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PACKAGE_PACKAGE_ASSETS_HPP
#define NBT_PACKAGE_PACKAGE_ASSETS_HPP

#include "nbt/core/status.hpp"
#include "nbt/package.h"

#include <stdint.h>

namespace nbt {
namespace package {

/* What nbt_package_copy_assets does. */
core::Status copyAssets(int fd, const nbt_package &verified, const char *dir,
                        void (*progress)(void *, uint64_t), void *context);

} // namespace package
} // namespace nbt

#endif
