// SPDX-License-Identifier: MPL-2.0
#include "nbt/package/presentation.hpp"
#include "nbt/package/manifest_scanner.hpp"
#include "nbt/package/tar_extractor.hpp"
#include <errno.h>
#include <string.h>
#include <unistd.h>
namespace nbt {
namespace package {
namespace {
struct Reader {
    Presentation &out;
    bool icon, name;
    char rawName[66];
    size_t nameSize;
    explicit Reader(Presentation &p) : out(p), icon(false), name(false), rawName(), nameSize(0) {
    }
    static core::Status take(void *raw, const char *path, uint64_t offset, const uint8_t *data,
                             size_t count) {
        Reader &r = *static_cast<Reader *>(raw);
        const bool art = !strcmp(path, "nbt/icon.png"), label = !strcmp(path, "nbt/name.txt");
        if (!art && !label) {
            return core::Status();
        }
        if (!data) {
            bool &seen = art ? r.icon : r.name;
            if (seen || !offset || offset > (art ? kIconMax : 65u)) {
                return core::Status::error(EINVAL, "invalid presentation entry");
            }
            seen = true;
            if (art) {
                r.out.icon.resize(static_cast<size_t>(offset));
            } else {
                r.nameSize = static_cast<size_t>(offset);
            }
            return core::Status();
        }
        if (art) {
            if (offset > r.out.icon.size() || count > r.out.icon.size() - offset) {
                return core::Status::error(EINVAL, "invalid icon size");
            }
            memcpy(r.out.icon.data() + offset, data, count);
        } else {
            if (offset > 65 || count > 65 - offset) {
                return core::Status::error(EINVAL, "invalid name size");
            }
            memcpy(r.rawName + offset, data, count);
        }
        return core::Status();
    }
};
} // namespace
core::Status readPresentation(int fd, const nbt_package &verified, Presentation &out) {
    out = Presentation();
    if (!verified.assets_size) {
        return core::Status();
    }
    if (!verified.executable_stored || verified.executable_stored >= verified.stored_size) {
        return core::Status::error(EINVAL, "invalid asset offset");
    }
    const off_t at = verified.payload_offset + static_cast<off_t>(verified.executable_stored);
    if (lseek(fd, at, SEEK_SET) != at) {
        return core::Status::fromErrno("asset seek failed");
    }
    Reader reader(out);
    TarExtractor tar(NULL, Reader::take, &reader);
    unsigned char hash[32];
    PackageStream::Decoded decoded;
    decoded.digest = core::Span<uint8_t>(hash, sizeof(hash));
    decoded.consume = TarExtractor::consume;
    decoded.consumer = &tar;
    core::Status status = PackageStream::decodeStream(
        fd, NBT_COMPRESSION_ZSTD, verified.stored_size - verified.executable_stored,
        verified.assets_size, decoded, "asset read failed", "invalid presentation");
    if (status.ok() && memcmp(hash, verified.assets_hash, sizeof(hash))) {
        status = core::Status::error(EINVAL, "asset archive changed");
    }
    if (status.ok()) {
        status = tar.finish();
    }
    if (status.ok() && reader.name) {
        size_t length = reader.nameSize;
        if (length && reader.rawName[length - 1] == '\n') {
            --length;
        }
        bool valid =
            length && length <= 64 && reader.rawName[0] != ' ' && reader.rawName[length - 1] != ' ';
        for (size_t i = 0; i < length; ++i) {
            if (reader.rawName[i] < 32 || reader.rawName[i] > 126) {
                valid = false;
            }
        }
        if (valid) {
            memcpy(out.name, reader.rawName, length);
            out.name[length] = 0;
        } else {
            status = core::Status::error(EINVAL, "invalid app name");
        }
    }
    if (!status.ok()) {
        out = Presentation();
    }
    return status;
}
} // namespace package
} // namespace nbt
