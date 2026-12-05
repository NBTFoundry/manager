// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PACKAGE_PRESENTATION_HPP
#define NBT_PACKAGE_PRESENTATION_HPP
#include "nbt/core/status.hpp"
#include "nbt/package.h"
#include <vector>
namespace nbt {
namespace package {
static const size_t kIconMax = 128u * 1024u;
struct Presentation {
    char name[65] = {};
    std::vector<uint8_t> icon;
};
// Reads only the reserved presentation entries; validates the entire archive and hash.
core::Status readPresentation(int fd, const nbt_package &verified, Presentation &out);
} // namespace package
} // namespace nbt
#endif
