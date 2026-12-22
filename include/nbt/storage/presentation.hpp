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
// The two apart: a menu names every application and shows the icons in sight only.
void installedName(nbt_fs *fs, const char *app, char (&out)[65]);
void installedIcon(nbt_fs *fs, const char *app, std::vector<uint8_t> &out);
} // namespace storage
} // namespace nbt
#endif
