// SPDX-License-Identifier: MPL-2.0
/* NBTMGR2's asset archive (PROTOCOL.md "Assets"): a POSIX ustar archive in one
 * zstd frame after the executable's, extracted under the application's assets
 * folder by nbt_package_copy_assets. */
#include "nbt/package/package_assets.hpp"

#include "nbt/package/manifest_scanner.hpp"
#include "nbt/package/tar_extractor.hpp"

#include <errno.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

namespace nbt {
namespace package {
namespace {

core::Status failure(const char *message) {
    return core::Status::error(EINVAL, message);
}

struct Progress {
    void (*report)(void *, uint64_t);
    void *context;
    uint64_t base;
};

void forward(void *context, uint64_t done) {
    const Progress *p = static_cast<const Progress *>(context);
    p->report(p->context, p->base + done);
}

} // namespace

core::Status copyAssets(int fd, const nbt_package &verified, const char *dir,
                        void (*progress)(void *, uint64_t), void *context) {
    if (!verified.assets_size) {
        return core::Status();
    }
    if (!dir || strlen(dir) + 1 + NBT_ASSET_PATH_MAX >= NBT_PATH_MAX ||
        verified.payload_offset <= 0 || !verified.executable_stored ||
        verified.executable_stored >= verified.stored_size) {
        return failure("invalid asset folder");
    }
    const off_t at = verified.payload_offset + static_cast<off_t>(verified.executable_stored);
    if (lseek(fd, at, SEEK_SET) != at) {
        return failure("truncated payload");
    }
    if (mkdir(dir, 0700)) {
        return core::Status::error(errno ? errno : EIO, "cannot create asset folder");
    }
    unsigned char digest[32];
    TarExtractor tar(dir);
    Progress forwarded = {progress, context, verified.executable_stored};
    PackageStream::Decoded decoded;
    decoded.digest = core::Span<uint8_t>(digest, sizeof(digest));
    decoded.consume = TarExtractor::consume;
    decoded.consumer = &tar;
    decoded.progress = progress ? forward : NULL;
    decoded.context = &forwarded;
    core::Status status = PackageStream::decodeStream(
        fd, NBT_COMPRESSION_ZSTD, verified.stored_size - verified.executable_stored,
        verified.assets_size, decoded, "payload read failed", "asset write failed");
    if (status.ok() && memcmp(digest, verified.assets_hash, sizeof(digest))) {
        status = failure("asset archive changed after verification");
    }
    return status.ok() ? tar.finish() : status;
}

} // namespace package
} // namespace nbt

int nbt_package_copy_assets(int fd, const nbt_package *verified, const char *dir,
                            void (*progress)(void *, uint64_t), void *context) {
    return verified && nbt::package::copyAssets(fd, *verified, dir, progress, context).ok() ? 0
                                                                                            : -1;
}
