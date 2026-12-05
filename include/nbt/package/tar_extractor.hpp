// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PACKAGE_TAR_EXTRACTOR_HPP
#define NBT_PACKAGE_TAR_EXTRACTOR_HPP

#include "nbt/core/status.hpp"
#include "nbt/fs.h"
#include "nbt/package.h"

#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

namespace nbt {
namespace package {

/* Extracts a POSIX ustar archive fed to it in pieces (PROTOCOL.md "Assets"):
 * regular files and folders only, each header's checksum, magic and path
 * checked, at most NBT_ASSETS_MAX entries, zeros after the end blocks. Files
 * are written under `dir` (which exists) as they arrive, never over another
 * entry; NULL `dir` only checks. Once the first failure is returned, every
 * later call fails. */
class TarExtractor {
public:
    typedef core::Status (*Observe)(void *, const char *, uint64_t, const uint8_t *, size_t);
    explicit TarExtractor(const char *dir, Observe observe = NULL, void *context = NULL);
    ~TarExtractor();
    TarExtractor(const TarExtractor &) = delete;
    TarExtractor &operator=(const TarExtractor &) = delete;

    core::Status take(const uint8_t *data, size_t count);
    /* After the last byte: the archive ended with its end blocks and held at
     * least one file. */
    core::Status finish();
    /* take() for PackageStream::Decoded::consume. */
    static core::Status consume(void *self, const uint8_t *data, size_t count);

private:
    enum State { kHeader, kData, kPadding, kEnd };
    core::Status header();
    core::Status open(bool folder, bool executable);
    core::Status closeFile();
    core::Status fail(const char *message);

    const char *dir_;
    size_t start_;
    char path_[NBT_PATH_MAX];
    unsigned char block_[512];
    size_t filled_;
    State state_;
    uint64_t left_;
    size_t padding_;
    uint64_t endBytes_;
    int out_;
    mode_t mode_;
    unsigned entries_;
    unsigned files_;
    bool failed_;
    Observe observe_;
    void *context_;
    char entry_[NBT_ASSET_PATH_MAX + 1];
    uint64_t offset_;
};

} // namespace package
} // namespace nbt

#endif
