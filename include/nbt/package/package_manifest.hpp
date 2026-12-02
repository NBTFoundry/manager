// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PACKAGE_PACKAGE_MANIFEST_HPP
#define NBT_PACKAGE_PACKAGE_MANIFEST_HPP

#include "nbt/core/status.hpp"
#include "nbt/package.h"

#include <stddef.h>
#include <stdint.h>
#include <sys/stat.h>

namespace nbt {
namespace package {

const size_t kPackageHeaderSize = 24;

/* The header: NBTMGR1 (the payload as is) or NBTMGR2 (zstd), both followed by
 * the manifest length, the signature length and the payload's length in the
 * file, which the file's size must match. */
struct PackageHead {
    unsigned format;
    uint32_t manifestSize;
    uint64_t storedSize;
};

/* Reads and checks the header at the start of `fd` (`st` its status) into `header`. */
core::Status readPackageHead(int fd, const struct stat &st, unsigned char *header,
                             PackageHead *head);
/* The manifest (NUL-terminated, changed in place) of a package with this header. */
core::Result<nbt_package> parsePackageManifest(char *manifest, const PackageHead &head);

} // namespace package
} // namespace nbt

#endif
