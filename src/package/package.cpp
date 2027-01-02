// SPDX-License-Identifier: MPL-2.0
#include "nbt/package/package_verifier.hpp"

#include "nbt/core/secure.hpp"
#include "nbt/crypto/sha256.hpp"
#include "nbt/package/manifest_scanner.hpp"
#include "nbt/package/package_manifest.hpp"
#include "nbt/util.h"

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

} // namespace

#ifdef NBT_TESTING
core::Result<nbt_package> PackageVerifier::parseManifestForTesting(core::Span<const uint8_t> text,
                                                                   uint64_t payloadSize,
                                                                   unsigned format) {
    unsigned char manifest[NBT_MANIFEST_MAX + 1];
    if (text.size() > NBT_MANIFEST_MAX ||
        (text.size() && (!text.data() || memchr(text.data(), 0, text.size())))) {
        return core::Result<nbt_package>::failure(failure("invalid manifest encoding"));
    }
    if (text.size()) {
        memcpy(manifest, text.data(), text.size());
    }
    manifest[text.size()] = 0;
    const PackageHead head = {format, static_cast<uint32_t>(text.size()), payloadSize};
    return parsePackageManifest(reinterpret_cast<char *>(manifest), head);
}
#endif

core::Result<nbt_package> PackageVerifier::peekApp(int fd) {
    unsigned char header[kPackageHeaderSize];
    unsigned char manifest[NBT_MANIFEST_MAX + 1];
    struct stat st;
    PackageHead head;
    if (fd < 0 || fstat(fd, &st) || !S_ISREG(st.st_mode)) {
        return core::Result<nbt_package>::failure(failure("invalid package file"));
    }
    const core::Status read = readPackageHead(fd, st, header, &head);
    if (!read.ok()) {
        return core::Result<nbt_package>::failure(read);
    }
    if (!PackageStream::readExact(fd, core::Span<uint8_t>(manifest, head.manifestSize)).ok() ||
        memchr(manifest, 0, head.manifestSize)) {
        return core::Result<nbt_package>::failure(failure("invalid package lengths"));
    }
    manifest[head.manifestSize] = 0;
    return parsePackageManifest(reinterpret_cast<char *>(manifest), head);
}

bool PackageVerifier::signedBy(int fd, const crypto::RsaPublicKey &key) {
    unsigned char header[kPackageHeaderSize];
    core::SecureBytes<NBT_SIGNATURE_SIZE> signature;
    unsigned char manifest[NBT_MANIFEST_MAX + 1];
    struct stat st;
    PackageHead head;
    if (fd < 0 || fstat(fd, &st) || !S_ISREG(st.st_mode) ||
        !readPackageHead(fd, st, header, &head).ok() ||
        !PackageStream::readExact(fd, core::Span<uint8_t>(manifest, head.manifestSize)).ok() ||
        !PackageStream::readExact(fd, core::Span<uint8_t>(signature.data(), signature.size()))
             .ok()) {
        return false;
    }
    crypto::Sha256 packageSha;
    return PackageStream::verifySignature(
               key, core::Span<const uint8_t>(header),
               core::Span<const uint8_t>(manifest, head.manifestSize),
               core::Span<const uint8_t>(signature.data(), signature.size()), &packageSha,
               "package digest failed", "invalid package signature")
        .ok();
}

core::Result<nbt_package> PackageVerifier::verify(int fd, const crypto::RsaPublicKey &key,
                                                  const char *appId, const char *compatibility) {
    unsigned char header[kPackageHeaderSize];
    core::SecureBytes<NBT_SIGNATURE_SIZE> signature;
    unsigned char manifest[NBT_MANIFEST_MAX + 1];
    core::SecureBytes<32> digest;
    core::SecureBytes<52> first;
    size_t firstSize = 0;
    struct stat st;
    PackageHead head;
    if (fd < 0 || !appId || !compatibility || fstat(fd, &st) || !S_ISREG(st.st_mode)) {
        return core::Result<nbt_package>::failure(failure("invalid package file"));
    }
    const core::Status read = readPackageHead(fd, st, header, &head);
    if (!read.ok()) {
        return core::Result<nbt_package>::failure(read);
    }
    if (!PackageStream::readExact(fd, core::Span<uint8_t>(manifest, head.manifestSize)).ok() ||
        !PackageStream::readExact(fd, core::Span<uint8_t>(signature.data(), signature.size()))
             .ok()) {
        return core::Result<nbt_package>::failure(failure("truncated package"));
    }
    if (memchr(manifest, 0, head.manifestSize)) {
        return core::Result<nbt_package>::failure(failure("invalid manifest encoding"));
    }
    manifest[head.manifestSize] = 0;

    crypto::Sha256 packageSha;
    const core::Status sigStatus = PackageStream::verifySignature(
        key, core::Span<const uint8_t>(header),
        core::Span<const uint8_t>(manifest, head.manifestSize),
        core::Span<const uint8_t>(signature.data(), signature.size()), &packageSha,
        "package digest failed", "invalid package signature");
    if (!sigStatus.ok()) {
        return core::Result<nbt_package>::failure(sigStatus);
    }

    core::Result<nbt_package> parsed =
        parsePackageManifest(reinterpret_cast<char *>(manifest), head);
    if (!parsed.ok()) {
        return parsed;
    }
    nbt_package out = parsed.value();
    if (strcmp(out.app, appId) || strcmp(out.compatibility, compatibility)) {
        return core::Result<nbt_package>::failure(failure("application or compatibility mismatch"));
    }
    out.payload_offset =
        static_cast<off_t>(kPackageHeaderSize + head.manifestSize + NBT_SIGNATURE_SIZE);

    // The bytes in the file, against the signed digest; then, for NBTMGR2, the
    // head of the executable they decompress to. The whole executable and the
    // asset archive are decompressed once, by the install (copyPayload,
    // copyAssets), which checks their digests.
    const core::Status streamStatus = PackageStream::hashStream(
        fd, head.storedSize, -1, core::Span<uint8_t>(first.data(), first.size()), &firstSize,
        &packageSha, core::Span<uint8_t>(digest.data(), digest.size()), "truncated payload",
        "package digest failed", NULL);
    if (!streamStatus.ok()) {
        return core::Result<nbt_package>::failure(streamStatus);
    }
    if (!packageSha.finish(core::Span<uint8_t>(out.package_hash, sizeof(out.package_hash))).ok()) {
        return core::Result<nbt_package>::failure(failure("package digest failed"));
    }
    if (memcmp(digest.data(), out.stored_hash, digest.size()) ||
        (out.compression == NBT_COMPRESSION_NONE &&
         memcmp(digest.data(), out.payload_hash, digest.size()))) {
        return core::Result<nbt_package>::failure(failure("invalid payload hash or ARM ELF"));
    }
    if (out.compression != NBT_COMPRESSION_NONE) {
        PackageStream::Decoded decoded;
        decoded.first = core::Span<uint8_t>(first.data(), first.size());
        decoded.firstSize = &firstSize;
        decoded.headOnly = true;
        const core::Status decodedStatus =
            lseek(fd, out.payload_offset, SEEK_SET) < 0
                ? failure("truncated payload")
                : PackageStream::decodeStream(fd, out.compression, out.executable_stored,
                                              out.payload_size, decoded, "truncated payload",
                                              "payload write failed");
        if (!decodedStatus.ok()) {
            return core::Result<nbt_package>::failure(decodedStatus);
        }
    }
    if (!PackageStream::validElf(core::Span<const uint8_t>(first.data(), firstSize), false,
                                 nbt_bridge_cap_has(out.bridge.uses, "runner"))) {
        return core::Result<nbt_package>::failure(failure("invalid payload hash or ARM ELF"));
    }
    return core::Result<nbt_package>::success(out);
}

core::Status PackageVerifier::copyPayload(int fd, const nbt_package &verified, int outputFd,
                                          void (*progress)(void *, uint64_t), void *context) {
    core::SecureBytes<32> digest;
    PackageStream::Decoded decoded;
    decoded.outputFd = outputFd;
    decoded.digest = core::Span<uint8_t>(digest.data(), digest.size());
    decoded.progress = progress;
    decoded.context = context;
    if (outputFd < 0 || verified.payload_offset <= 0 ||
        lseek(fd, verified.payload_offset, SEEK_SET) != verified.payload_offset) {
        return failure("invalid payload source");
    }
    const core::Status status = PackageStream::decodeStream(
        fd, verified.compression, verified.executable_stored, verified.payload_size, decoded,
        "payload read failed", "payload write failed");
    if (!status.ok()) {
        return status;
    }
    if (!nbt_constant_equal(digest.data(), verified.payload_hash, digest.size())) {
        return failure("payload changed after verification");
    }
    return core::Status();
}

} // namespace package
} // namespace nbt

int nbt_package_peek_app(int fd, char app[NBT_ID_MAX + 1]) {
    if (!app) {
        return -1;
    }
    nbt::core::Result<nbt_package> result = nbt::package::PackageVerifier::peekApp(fd);
    if (!result.ok()) {
        return -1;
    }
    memcpy(app, result.value().app, strlen(result.value().app) + 1);
    return 0;
}

int nbt_package_copy_payload(int fd, const nbt_package *verified, int outputFd,
                             void (*progress)(void *, uint64_t), void *context) {
    return verified && nbt::package::PackageVerifier::copyPayload(fd, *verified, outputFd, progress,
                                                                  context)
                           .ok()
               ? 0
               : -1;
}

int nbt_package_verify(int fd, int publicKeyFd, const char *appId, const char *compatibility,
                       nbt_package *out, char *error, unsigned errorSize) {
    if (!out) {
        return nbt::package::PackageStream::legacyError(error, errorSize, "invalid package file");
    }
    const nbt::core::Result<nbt::crypto::RsaPublicKey> key =
        nbt::package::PackageStream::readKey(publicKeyFd, false);
    if (!key.ok()) {
        memset(out, 0, sizeof(*out));
        return nbt::package::PackageStream::legacyError(error, errorSize, key.status().message());
    }
    return nbt::package::verifyPackage(fd, key.value(), appId, compatibility, out, error,
                                       errorSize);
}

namespace nbt {
namespace package {

int verifyPackage(int fd, const crypto::RsaPublicKey &key, const char *appId,
                  const char *compatibility, nbt_package *out, char *error, unsigned errorSize) {
    memset(out, 0, sizeof(*out));
    core::Result<nbt_package> result = PackageVerifier::verify(fd, key, appId, compatibility);
    if (!result.ok()) {
        return PackageStream::legacyError(error, errorSize, result.status().message());
    }
    *out = result.value();
    if (error && errorSize) {
        error[0] = 0;
    }
    return 0;
}

} // namespace package
} // namespace nbt
