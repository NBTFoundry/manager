// SPDX-License-Identifier: MPL-2.0
#include "nbt/storage/presentation.hpp"
#include <string.h>
namespace nbt {
namespace storage {
namespace {
const size_t kHeader = 8 + 32 + 65;
}
bool savePresentation(nbt_fs *fs, int fd, const nbt_package &verified) {
    package::Presentation presentation;
    if (!package::readPresentation(fd, verified, presentation).ok()) {
        return false;
    }
    std::vector<uint8_t> bytes(kHeader + presentation.icon.size(), 0);
    memcpy(bytes.data(), "NBTPRES1", 8);
    memcpy(bytes.data() + 8, verified.package_hash, 32);
    memcpy(bytes.data() + 40, presentation.name, sizeof(presentation.name));
    if (!presentation.icon.empty()) {
        memcpy(bytes.data() + kHeader, presentation.icon.data(), presentation.icon.size());
    }
    return !nbt_fs_replace_text(fs, NBT_FS_REVIEW_PRESENTATION_NEXT, NBT_FS_REVIEW_PRESENTATION,
                                "manager", reinterpret_cast<const char *>(bytes.data()),
                                bytes.size());
}

} // namespace storage
} // namespace nbt
