// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PACKAGE_MANIFEST_SCANNER_HPP
#define NBT_PACKAGE_MANIFEST_SCANNER_HPP

#include "nbt/core/span.hpp"
#include "nbt/core/status.hpp"
#include "nbt/crypto/rsa_public_key.hpp"
#include "nbt/crypto/sha256.hpp"

#include <stddef.h>
#include <stdint.h>

namespace nbt {
namespace package {

class PackageStream {
public:
    static uint32_t be32(const unsigned char *p);
    static uint64_t be64(const unsigned char *p);
    static core::Status readExact(int fd, core::Span<uint8_t> output);
    /* ELF32 LSB of the unit's CPU (nbt/platform/unit.hpp), ET_EXEC or ET_DYN. `payload`:
     * one nbt-runner runs, whose calls are soft-float on every ARM unit. */
    static bool validElf(core::Span<const uint8_t> bytes, bool sharedLibraryOnly,
                         bool payload = false);
    /* A key file for verifySignature; its errors name the manager's key or the trusted one. */
    static core::Result<crypto::RsaPublicKey> readKey(int fd, bool managerKey);
    static core::Status
    verifySignature(const crypto::RsaPublicKey &key, core::Span<const uint8_t> header,
                    core::Span<const uint8_t> manifest, core::Span<const uint8_t> signature,
                    crypto::Sha256 *packageSha, const char *digestErr, const char *sigErr);
    static core::Status hashStream(int fd, uint64_t size, int outputFd,
                                   core::Span<uint8_t> firstOut, size_t *firstSizeOut,
                                   crypto::Sha256 *packageSha, core::Span<uint8_t> digestOut,
                                   const char *readErr, const char *digestErr, const char *writeErr,
                                   crypto::Sha256 *payloadSha = NULL);
    static int legacyError(char *error, unsigned size, const char *message);

    /* Where decodeStream puts the decoded bytes: written to outputFd (>= 0),
     * copied to `memory` (exactly the decoded size), the first bytes kept,
     * their SHA-256 in `digest`, handed to `consume` (its failure stops the
     * decoding). `progress` is told the stored bytes read. `headOnly`: stops
     * once `first` is full (no size or digest check). */
    struct Decoded {
        Decoded()
            : outputFd(-1), memory(), first(), firstSize(NULL), digest(), consume(NULL),
              consumer(NULL), progress(NULL), context(NULL), headOnly(false) {
        }
        int outputFd;
        core::Span<uint8_t> memory;
        core::Span<uint8_t> first;
        size_t *firstSize;
        core::Span<uint8_t> digest;
        core::Status (*consume)(void *consumer, const uint8_t *data, size_t count);
        void *consumer;
        void (*progress)(void *context, uint64_t storedDone);
        void *context;
        bool headOnly;
    };
    /* Reads `storedSize` bytes from fd's offset, stored as `compression`
     * (NBT_COMPRESSION_*), which must decode to exactly `size` bytes: zstd is
     * one frame that ends with the stored bytes. */
    static core::Status decodeStream(int fd, unsigned compression, uint64_t storedSize,
                                     uint64_t size, const Decoded &out, const char *readErr,
                                     const char *writeErr);
};

} // namespace package
} // namespace nbt

#endif
