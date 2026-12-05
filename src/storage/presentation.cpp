// SPDX-License-Identifier: MPL-2.0
#include "nbt/storage/presentation.hpp"
#include "nbt/core/unique_fd.hpp"
#include "nbt/util.h"
#include <errno.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
namespace nbt {
namespace storage {
namespace {
const size_t kHeader = 8 + 32 + 65;
bool readFile(int fd, std::vector<uint8_t> &out, size_t limit) {
    struct stat st;
    if (fd < 0 || fstat(fd, &st) || st.st_size < 0 || static_cast<uint64_t>(st.st_size) > limit) {
        return false;
    }
    out.resize(static_cast<size_t>(st.st_size));
    size_t done = 0;
    while (done < out.size()) {
        const ssize_t n = read(fd, out.data() + done, out.size() - done);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            return false;
        }
        done += static_cast<size_t>(n);
    }
    return true;
}
bool name(const uint8_t *data, size_t length, char (&out)[65]) {
    if (length && data[length - 1] == '\n') {
        --length;
    }
    if (!length || length > 64 || data[0] == ' ' || data[length - 1] == ' ') {
        return false;
    }
    for (size_t i = 0; i < length; ++i) {
        if (data[i] < 32 || data[i] > 126) {
            return false;
        }
    }
    memcpy(out, data, length);
    out[length] = 0;
    return true;
}
} // namespace
bool loadPresentation(nbt_fs *fs, const unsigned char digest[32], package::Presentation &out) {
    out = package::Presentation();
    core::UniqueFd fd(nbt_fs_open(fs, NBT_FS_REVIEW_PRESENTATION, "manager", NULL, NBT_FS_READ));
    std::vector<uint8_t> bytes;
    if (!readFile(fd.get(), bytes, kHeader + package::kIconMax) || bytes.size() < kHeader ||
        memcmp(bytes.data(), "NBTPRES1", 8) || memcmp(bytes.data() + 8, digest, 32) || bytes[104]) {
        return false;
    }
    memcpy(out.name, bytes.data() + 40, 65);
    out.icon.assign(bytes.begin() + kHeader, bytes.end());
    return true;
}
bool presentationDigest(nbt_fs *fs, const char *app, unsigned char (&hash)[32]) {
    memset(hash, 0, sizeof(hash));
    core::UniqueFd fd(nbt_fs_open(fs, NBT_FS_RECORD, app, NULL, NBT_FS_READ));
    std::vector<uint8_t> bytes;
    if (!readFile(fd.get(), bytes, 512 + NBT_BRIDGE_TEXT_MAX)) {
        return false;
    }
    bytes.push_back(0);
    const char *text = reinterpret_cast<const char *>(bytes.data());
    const char *assets = strstr(text, "\nassets=");
    if (!assets) {
        return true;
    }
    assets += 8;
    if (strlen(assets) != 65 || assets[64] != '\n') {
        return false;
    }
    char hex[65];
    memcpy(hex, assets, 64);
    hex[64] = 0;
    return !nbt_hex_decode(hex, hash, 32);
}
bool installedPresentation(nbt_fs *fs, const char *app, package::Presentation &out) {
    out = package::Presentation();
    core::UniqueFd label(nbt_fs_open(fs, NBT_FS_APP_NAME, app, NULL, NBT_FS_READ));
    std::vector<uint8_t> text;
    if (readFile(label.get(), text, 65)) {
        (void)name(text.data(), text.size(), out.name);
    }
    core::UniqueFd icon(nbt_fs_open(fs, NBT_FS_APP_ICON, app, NULL, NBT_FS_READ));
    if (!readFile(icon.get(), out.icon, package::kIconMax)) {
        out.icon.clear();
    }
    return out.name[0] || !out.icon.empty();
}
} // namespace storage
} // namespace nbt
