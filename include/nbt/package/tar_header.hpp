// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PACKAGE_TAR_HEADER_HPP
#define NBT_PACKAGE_TAR_HEADER_HPP
#include "nbt/package.h"
namespace nbt {
namespace package {
struct TarEntry {
    char path[NBT_ASSET_PATH_MAX + 2];
    uint64_t size;
    bool folder, executable;
};
bool tarHeader(const unsigned char (&block)[512], TarEntry &entry);
bool tarZeros(const unsigned char *data, size_t count);
} // namespace package
} // namespace nbt
#endif
