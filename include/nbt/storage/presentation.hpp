// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_STORAGE_PRESENTATION_HPP
#define NBT_STORAGE_PRESENTATION_HPP
#include "nbt/package/presentation.hpp"
#include "nbt/storage/managed_root.hpp"
namespace nbt {
namespace storage {
// Single atomic, bounded preview, bound to the verified package digest.
bool savePresentation(nbt_fs *fs, int fd, const nbt_package &verified);
bool loadPresentation(nbt_fs *fs, const unsigned char digest[32], package::Presentation &out);
bool presentationDigest(nbt_fs *fs, const char *app, unsigned char (&hash)[32]);
bool installedPresentation(nbt_fs *fs, const char *app, package::Presentation &out);
} // namespace storage
} // namespace nbt
#endif
