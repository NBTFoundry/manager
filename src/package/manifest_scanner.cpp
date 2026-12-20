// SPDX-License-Identifier: MPL-2.0
#include "nbt/package/manifest_scanner.hpp"

#include "nbt/core/secure.hpp"
#include "nbt/crypto/rsa_public_key.hpp"
#include "nbt/package.h"
#include "nbt/platform/unit.hpp"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <zstd.h>

namespace nbt {
namespace package {
namespace {

core::Status failure(const char *message) {
    return core::Status::error(EINVAL, message);
}

core::Result<crypto::RsaPublicKey> readKey(int fd, bool managerKey) {
    core::Result<crypto::RsaPublicKey> key = crypto::RsaPublicKey::fromPemFd(fd);
    if (key.ok()) {
        return key;
    }
    const char *message = key.status().message();
    if (managerKey) {
        if (!strcmp(message, "cannot seek public key") ||
            !strcmp(message, "cannot open public key")) {
            return core::Result<crypto::RsaPublicKey>::failure(failure("cannot open manager key"));
        }
        return core::Result<crypto::RsaPublicKey>::failure(failure("invalid manager key"));
    }
    if (!strcmp(message, "cannot seek public key")) {
        return core::Result<crypto::RsaPublicKey>::failure(failure("cannot seek trusted key"));
    }
    if (!strcmp(message, "cannot open public key")) {
        return core::Result<crypto::RsaPublicKey>::failure(failure("cannot open trusted key"));
    }
    return core::Result<crypto::RsaPublicKey>::failure(failure("invalid trusted RSA-3072 key"));
}

core::Status writeExact(int fd, const unsigned char *data, size_t size, const char *writeErr) {
    size_t written = 0;
    while (written < size) {
        const ssize_t result = write(fd, data + written, size - written);
        if (result < 0 && errno == EINTR) {
            continue;
        }
        if (result <= 0) {
            return failure(writeErr);
        }
        written += static_cast<size_t>(result);
    }
    return core::Status();
}

/* The decoded bytes of decodeStream, in order: counted, kept, hashed, written. */
class DecodedSink {
public:
    DecodedSink(const PackageStream::Decoded &out, uint64_t size)
        : out_(out), size_(size), done_(0) {
        if (out_.firstSize) {
            *out_.firstSize = 0;
        }
    }
    core::Status take(const unsigned char *data, size_t count, const char *writeErr) {
        if (count > size_ - done_) {
            return failure("invalid compressed payload");
        }
        if (out_.firstSize && *out_.firstSize < out_.first.size()) {
            const size_t room = out_.first.size() - *out_.firstSize;
            const size_t copied = count < room ? count : room;
            memcpy(out_.first.data() + *out_.firstSize, data, copied);
            *out_.firstSize += copied;
        }
        if (!out_.memory.empty()) {
            if (out_.memory.size() != size_) {
                return failure(writeErr);
            }
            memcpy(out_.memory.data() + done_, data, count);
        }
        if (!sha_.update(core::Span<const uint8_t>(data, count)).ok()) {
            return failure("payload digest failed");
        }
        core::Status passed =
            out_.outputFd >= 0 ? writeExact(out_.outputFd, data, count, writeErr) : core::Status();
        if (passed.ok() && out_.consume) {
            passed = out_.consume(out_.consumer, data, count);
        }
        if (!passed.ok()) {
            return passed;
        }
        done_ += count;
        return core::Status();
    }
    core::Status finish() {
        if (done_ != size_) {
            return failure("invalid compressed payload");
        }
        if (!out_.digest.empty() && !sha_.finish(out_.digest).ok()) {
            return failure("payload digest failed");
        }
        return core::Status();
    }

private:
    const PackageStream::Decoded &out_;
    const uint64_t size_;
    uint64_t done_;
    crypto::Sha256 sha_;
};

/* One zstd frame, which must end exactly with the stored bytes; its window is
 * bounded (NBT_ZSTD_WINDOW_LOG_MAX), so is the memory it takes. */
class ZstdReader {
public:
    ZstdReader() : context_(NULL), ended_(false) {
    }
    ~ZstdReader() {
        ZSTD_freeDCtx(context_);
    }
    ZstdReader(const ZstdReader &) = delete;
    ZstdReader &operator=(const ZstdReader &) = delete;
    bool start() {
        context_ = ZSTD_createDCtx();
        return context_ && !ZSTD_isError(ZSTD_DCtx_setParameter(context_, ZSTD_d_windowLogMax,
                                                                NBT_ZSTD_WINDOW_LOG_MAX));
    }
    bool ended() const {
        return ended_;
    }
    core::Status feed(const unsigned char *in, size_t count, DecodedSink &sink,
                      const char *writeErr) {
        unsigned char out[8192];
        ZSTD_inBuffer input = {in, count, 0};
        if (ended_) {
            return failure("invalid compressed payload"); // bytes after the frame
        }
        while (input.pos < input.size || !ended_) {
            ZSTD_outBuffer output = {out, sizeof(out), 0};
            const size_t left = ZSTD_decompressStream(context_, &output, &input);
            if (ZSTD_isError(left)) {
                return failure("invalid compressed payload");
            }
            const core::Status taken = sink.take(out, output.pos, writeErr);
            if (!taken.ok()) {
                return taken;
            }
            if (!left) { // the frame decoded and flushed
                ended_ = true;
                return input.pos < input.size ? failure("invalid compressed payload")
                                              : core::Status();
            }
            if (input.pos == input.size && output.pos < output.size) {
                return core::Status(); // all it can give: more input needed
            }
        }
        return core::Status();
    }

private:
    ZSTD_DCtx *context_;
    bool ended_;
};

} // namespace

uint32_t PackageStream::be32(const unsigned char *p) {
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) | p[3];
}

uint64_t PackageStream::be64(const unsigned char *p) {
    return (static_cast<uint64_t>(be32(p)) << 32) | be32(p + 4);
}

core::Status PackageStream::readExact(int fd, core::Span<uint8_t> output) {
    size_t offset = 0;
    while (offset < output.size()) {
        const ssize_t count = read(fd, output.data() + offset, output.size() - offset);
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count <= 0) {
            return core::Status::error(EIO, "truncated input");
        }
        offset += static_cast<size_t>(count);
    }
    return core::Status();
}

bool PackageStream::validElf(core::Span<const uint8_t> bytes, bool sharedLibraryOnly) {
    if (bytes.size() < 52 ||
        memcmp(bytes.data(),
               "\x7f"
               "ELF\x01\x01\x01",
               7) ||
        (bytes[18] | (static_cast<unsigned>(bytes[19]) << 8)) != platform::unit().elfMachine) {
        return false;
    }
    const unsigned type = bytes[16] | (static_cast<unsigned>(bytes[17]) << 8);
    return sharedLibraryOnly ? (type == 3) : (type == 2 || type == 3);
}

core::Status PackageStream::verifySignature(int keyFd, bool managerKey,
                                            core::Span<const uint8_t> header,
                                            core::Span<const uint8_t> manifest,
                                            core::Span<const uint8_t> signature,
                                            crypto::Sha256 *packageSha, const char *digestErr,
                                            const char *sigErr) {
    core::Result<crypto::RsaPublicKey> keyResult = readKey(keyFd, managerKey);
    if (!keyResult.ok()) {
        return keyResult.status();
    }
    const crypto::RsaPublicKey key = std::move(keyResult.value());
    core::SecureBytes<32> digest;
    crypto::Sha256 sha;
    if (!sha.update(header).ok() || !sha.update(manifest).ok() ||
        !sha.finish(core::Span<uint8_t>(digest.data(), digest.size())).ok()) {
        return failure(digestErr);
    }
    if (!key.verifySha256(core::Span<const uint8_t>(digest.data(), digest.size()), signature)
             .ok()) {
        return failure(sigErr);
    }
    if (!packageSha->update(header).ok() || !packageSha->update(manifest).ok() ||
        !packageSha->update(signature).ok()) {
        return failure(digestErr);
    }
    return core::Status();
}

core::Status PackageStream::hashStream(int fd, uint64_t size, int outputFd,
                                       core::Span<uint8_t> firstOut, size_t *firstSizeOut,
                                       crypto::Sha256 *packageSha, core::Span<uint8_t> digestOut,
                                       const char *readErr, const char *digestErr,
                                       const char *writeErr, crypto::Sha256 *payloadSha) {
    unsigned char buffer[8192];
    crypto::Sha256 sha;
    uint64_t remaining = size;
    if (firstSizeOut) {
        *firstSizeOut = 0;
    }
    while (remaining) {
        const size_t count =
            remaining < sizeof(buffer) ? static_cast<size_t>(remaining) : sizeof(buffer);
        if (!readExact(fd, core::Span<uint8_t>(buffer, count)).ok()) {
            return failure(readErr);
        }
        if (firstSizeOut && *firstSizeOut < firstOut.size()) {
            size_t copied = firstOut.size() - *firstSizeOut;
            if (copied > count) {
                copied = count;
            }
            memcpy(firstOut.data() + *firstSizeOut, buffer, copied);
            *firstSizeOut += copied;
        }
        if (!sha.update(core::Span<const uint8_t>(buffer, count)).ok() ||
            (packageSha && !packageSha->update(core::Span<const uint8_t>(buffer, count)).ok()) ||
            (payloadSha && !payloadSha->update(core::Span<const uint8_t>(buffer, count)).ok())) {
            return failure(digestErr);
        }
        if (outputFd >= 0) {
            const core::Status writeStatus = writeExact(outputFd, buffer, count, writeErr);
            if (!writeStatus.ok()) {
                return writeStatus;
            }
        }
        remaining -= count;
    }
    if (!sha.finish(digestOut).ok()) {
        return failure(digestErr);
    }
    return core::Status();
}

core::Status PackageStream::decodeStream(int fd, unsigned compression, uint64_t storedSize,
                                         uint64_t size, const Decoded &out, const char *readErr,
                                         const char *writeErr) {
    unsigned char buffer[8192];
    DecodedSink sink(out, size);
    ZstdReader zstd;
    if (compression > NBT_COMPRESSION_ZSTD ||
        (compression == NBT_COMPRESSION_NONE && storedSize != size) ||
        (compression == NBT_COMPRESSION_ZSTD && !zstd.start())) {
        return failure("invalid compressed payload");
    }
    uint64_t consumed = 0;
    while (consumed < storedSize) {
        const uint64_t left = storedSize - consumed;
        const size_t count = left < sizeof(buffer) ? static_cast<size_t>(left) : sizeof(buffer);
        if (!readExact(fd, core::Span<uint8_t>(buffer, count)).ok()) {
            return failure(readErr);
        }
        const core::Status status = compression == NBT_COMPRESSION_ZSTD
                                        ? zstd.feed(buffer, count, sink, writeErr)
                                        : sink.take(buffer, count, writeErr);
        if (!status.ok()) {
            return status;
        }
        consumed += count;
        if (out.progress) {
            out.progress(out.context, consumed);
        }
        if (out.headOnly && out.firstSize && *out.firstSize == out.first.size()) {
            return core::Status();
        }
    }
    if (out.headOnly) {
        return failure("invalid compressed payload"); // shorter than its head
    }
    if (compression == NBT_COMPRESSION_ZSTD && !zstd.ended()) {
        return failure("invalid compressed payload"); // cut short
    }
    return sink.finish();
}

int PackageStream::legacyError(char *error, unsigned size, const char *message) {
    if (error && size) {
        snprintf(error, size, "%s", message);
    }
    return -1;
}

} // namespace package
} // namespace nbt
