// SPDX-License-Identifier: MPL-2.0
/* The description of an NBTDLT1 patch and its checks (nbt/package/patch.hpp);
 * patch_apply.cpp makes the new file. */
#include "nbt/package/patch.hpp"

#include "nbt/core/secure.hpp"
#include "nbt/crypto/sha256.hpp"
#include "nbt/package/manifest_scanner.hpp"
#include "nbt/package/package_manifest.hpp"
#include "nbt/release.h"
#include "nbt/util.h"

#include <errno.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

namespace nbt {
namespace package {
namespace {

const size_t kHeader = 16;
const uint32_t kManifestMax = 1024;
const uint64_t kReleaseMax = NBT_RELEASE_PAYLOAD_MAX + 8192u; // its header and manifest too
// The update's own header, manifest and signature.
const size_t kHeadMax = kPackageHeaderSize + NBT_MANIFEST_MAX + NBT_SIGNATURE_SIZE;

core::Status failure(const char *message) {
    return core::Status::error(EINVAL, message);
}

core::Result<Patch> refused(const char *message) {
    return core::Result<Patch>::failure(failure(message));
}

bool number(char **p, const char *name, uint64_t max, uint64_t *out) {
    const char *s = nbt_field(p, name);
    return s && !nbt_parse_u64(s, out, 0) && *out <= max;
}

bool digest(char **p, const char *name, unsigned char out[32]) {
    const char *s = nbt_field(p, name);
    return s && !nbt_hex_decode(s, out, 32);
}

/* The file's parts before its payload, as read. */
struct PatchFile {
    unsigned char header[kHeader];
    unsigned char manifest[kManifestMax + 1];
    uint32_t manifestSize;
    unsigned char signature[NBT_SIGNATURE_SIZE];
    unsigned char head[kHeadMax + 1];
    uint64_t headSize;
    uint64_t storedSize;
    unsigned char storedHash[32];
};

/* The manifest's lines, each in its place and no other (PROTOCOL.md). */
bool parseLines(char *p, PatchFile &file, Patch &out, uint64_t payload) {
    char *app = nbt_field(&p, "app");
    if (!nbt_token_valid(app, NBT_ID_MAX, 0)) {
        return false;
    }
    memcpy(out.target.app, app, strlen(app) + 1);
    out.manager = !strcmp(app, "manager");
    const uint64_t max = out.manager ? kReleaseMax : NBT_PAYLOAD_MAX;
    char *version = nbt_field(&p, "version");
    if (!nbt_token_valid(version, NBT_VERSION_MAX, NBT_TOKEN_UPPER | NBT_TOKEN_DOT)) {
        return false;
    }
    memcpy(out.target.version, version, strlen(version) + 1);
    if (!number(&p, "base_size", max, &out.baseSize) || !digest(&p, "base_sha256", out.baseHash) ||
        !number(&p, "size", max, &out.size) || !digest(&p, "sha256", out.hash) ||
        !number(&p, "head_size", kHeadMax, &file.headSize) ||
        !number(&p, "segments_size", payload, &out.segmentsSize)) {
        return false;
    }
    const char *assets = nbt_field(&p, "assets");
    if (!assets || (strcmp(assets, "none") && strcmp(assets, "kept") && strcmp(assets, "full"))) {
        return false;
    }
    const bool full = !strcmp(assets, "full");
    out.target.assets_kept = !strcmp(assets, "kept");
    if ((out.target.assets_kept && !digest(&p, "assets_tree", out.assetsTree)) ||
        !number(&p, "stored_size", payload, &file.storedSize) || file.storedSize != payload ||
        !digest(&p, "stored_sha256", file.storedHash) || *p || out.size < 52 || !out.segmentsSize ||
        file.headSize > payload || out.segmentsSize > payload - file.headSize ||
        (full ? out.segmentsSize == payload - file.headSize
              : out.segmentsSize != payload - file.headSize)) {
        return false;
    }
    return out.manager ? !file.headSize && !full && !out.target.assets_kept
                       : file.headSize > kPackageHeaderSize + NBT_SIGNATURE_SIZE && out.baseSize;
}

/* An application's own manifest, from its full package: it must describe the
 * very file and assets the patch gives. */
core::Status parseTarget(PatchFile &file, Patch &out, bool full) {
    unsigned char manifest[NBT_MANIFEST_MAX + 1];
    PackageHead head;
    const core::Status read = parsePackageHead(file.head, &head);
    if (!read.ok()) {
        return read;
    }
    if (kPackageHeaderSize + head.manifestSize + NBT_SIGNATURE_SIZE != file.headSize ||
        memchr(file.head + kPackageHeaderSize, 0, head.manifestSize)) {
        return failure("invalid patch");
    }
    memcpy(manifest, file.head + kPackageHeaderSize, head.manifestSize);
    manifest[head.manifestSize] = 0;
    const core::Result<nbt_package> parsed =
        parsePackageManifest(reinterpret_cast<char *>(manifest), head);
    if (!parsed.ok()) {
        return parsed.status();
    }
    const nbt_package &target = parsed.value();
    const bool kept = out.target.assets_kept != 0;
    if (strcmp(target.app, out.target.app) || strcmp(target.version, out.target.version) ||
        target.payload_size != out.size || memcmp(target.payload_hash, out.hash, 32) ||
        (target.assets_size != 0) != (kept || full)) {
        return failure("invalid patch");
    }
    out.target = target;
    out.target.assets_kept = kept;
    // The bytes in this file, where the package's readers look for them.
    out.target.compression = kCompressionPatch;
    out.target.payload_offset = out.segments;
    out.target.executable_stored = out.segmentsSize;
    out.target.stored_size = file.storedSize - file.headSize;
    memset(out.target.stored_hash, 0, sizeof(out.target.stored_hash)); // the patch's own is checked
    return core::Status();
}

core::Result<Patch> readPatch(int fd, PatchFile &file) {
    struct stat st;
    Patch out;
    memset(&out, 0, sizeof(out));
    if (fd < 0 || fstat(fd, &st) || !S_ISREG(st.st_mode) || lseek(fd, 0, SEEK_SET) < 0 ||
        !PackageStream::readExact(fd, core::Span<uint8_t>(file.header, kHeader)).ok() ||
        memcmp(file.header, "NBTDLT1\n", 8)) {
        return refused("invalid patch");
    }
    file.manifestSize = PackageStream::be32(file.header + 8);
    const uint64_t size = static_cast<uint64_t>(st.st_size);
    if (!file.manifestSize || file.manifestSize > kManifestMax ||
        PackageStream::be32(file.header + 12) != NBT_SIGNATURE_SIZE ||
        size <= kHeader + file.manifestSize + NBT_SIGNATURE_SIZE ||
        !PackageStream::readExact(fd, core::Span<uint8_t>(file.manifest, file.manifestSize)).ok() ||
        !PackageStream::readExact(fd, core::Span<uint8_t>(file.signature)).ok() ||
        memchr(file.manifest, 0, file.manifestSize)) {
        return refused("invalid patch");
    }
    file.manifest[file.manifestSize] = 0;
    char lines[kManifestMax + 1];
    memcpy(lines, file.manifest, file.manifestSize + 1);
    const uint64_t payloadAt = kHeader + file.manifestSize + NBT_SIGNATURE_SIZE;
    if (!parseLines(lines, file, out, size - payloadAt) ||
        !PackageStream::readExact(
             fd, core::Span<uint8_t>(file.head, static_cast<size_t>(file.headSize)))
             .ok()) {
        return refused("invalid patch");
    }
    out.headSize = file.headSize;
    out.segments = static_cast<off_t>(payloadAt + file.headSize);
    if (!out.manager) {
        const bool full = out.segmentsSize != file.storedSize - file.headSize;
        const core::Status target = parseTarget(file, out, full);
        if (!target.ok()) {
            return core::Result<Patch>::failure(target);
        }
    }
    return core::Result<Patch>::success(out);
}

core::Status signedWith(const crypto::RsaPublicKey &key, const unsigned char *header, size_t headerSize,
                        const unsigned char *manifest, size_t manifestSize,
                        const unsigned char *signature, crypto::Sha256 *all) {
    return PackageStream::verifySignature(key,
                                          core::Span<const uint8_t>(header, headerSize),
                                          core::Span<const uint8_t>(manifest, manifestSize),
                                          core::Span<const uint8_t>(signature, NBT_SIGNATURE_SIZE),
                                          all, "patch digest failed", "invalid patch signature");
}

} // namespace

bool isPatch(int fd) {
    char magic[8];
    return fd >= 0 && pread(fd, magic, sizeof(magic), 0) == static_cast<ssize_t>(sizeof(magic)) &&
           !memcmp(magic, "NBTDLT1\n", sizeof(magic));
}

core::Result<Patch> peekPatch(int fd) {
    PatchFile file;
    return readPatch(fd, file);
}

core::Result<Patch> verifyPatch(int fd, const crypto::RsaPublicKey &key, bool managerKey) {
    PatchFile file;
    core::Result<Patch> read = readPatch(fd, file);
    if (!read.ok()) {
        return read;
    }
    Patch out = read.value();
    if (out.manager != managerKey) {
        return refused("invalid patch");
    }
    crypto::Sha256 all;
    core::Status status = signedWith(key, file.header, kHeader, file.manifest,
                                     file.manifestSize, file.signature, &all);
    if (status.ok() && !out.manager) {
        crypto::Sha256 unused;
        const size_t manifestSize =
            static_cast<size_t>(file.headSize) - kPackageHeaderSize - NBT_SIGNATURE_SIZE;
        status =
            signedWith(key, file.head, kPackageHeaderSize, file.head + kPackageHeaderSize,
                       manifestSize, file.head + kPackageHeaderSize + manifestSize, &unused);
    }
    if (!status.ok()) {
        return core::Result<Patch>::failure(status);
    }
    core::SecureBytes<32> stored;
    const off_t payloadAt = out.segments - static_cast<off_t>(file.headSize);
    if (lseek(fd, payloadAt, SEEK_SET) != payloadAt) {
        return refused("truncated patch");
    }
    status = PackageStream::hashStream(fd, file.storedSize, -1, core::Span<uint8_t>(), NULL, &all,
                                       core::Span<uint8_t>(stored.data(), stored.size()),
                                       "truncated patch", "patch digest failed", NULL);
    if (!status.ok()) {
        return core::Result<Patch>::failure(status);
    }
    if (!nbt_constant_equal(stored.data(), file.storedHash, stored.size()) ||
        !all.finish(core::Span<uint8_t>(out.target.package_hash)).ok()) {
        return refused("invalid patch hash");
    }
    return core::Result<Patch>::success(out);
}

} // namespace package
} // namespace nbt
