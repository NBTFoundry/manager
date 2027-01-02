// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PACKAGE_PACKAGE_VERIFIER_HPP
#define NBT_PACKAGE_PACKAGE_VERIFIER_HPP

#include "nbt/core/span.hpp"
#include "nbt/core/status.hpp"
#include "nbt/crypto/rsa_public_key.hpp"
#include "nbt/package.h"

namespace nbt {
namespace package {

class PackageVerifier {
public:
    static core::Result<nbt_package> peekApp(int fd);
    static core::Result<nbt_package> verify(int fd, const crypto::RsaPublicKey &key,
                                            const char *appId, const char *compatibility);
    /* Whether the key's signature over the header and manifest is the
     * package's: no payload hashing, so cheap enough to try several keys.
     * verify() still checks the whole package. */
    static bool signedBy(int fd, const crypto::RsaPublicKey &key);
    /* The executable of a verified package to outputFd (nbt_package_copy_payload). */
    static core::Status copyPayload(int fd, const nbt_package &verified, int outputFd,
                                    void (*progress)(void *, uint64_t), void *context);
#ifdef NBT_TESTING
    /* format: 1 or 2 (NBTMGR1, NBTMGR2); payloadSize: the bytes in the file. */
    static core::Result<nbt_package> parseManifestForTesting(core::Span<const uint8_t> text,
                                                             uint64_t payloadSize,
                                                             unsigned format = 1);
#endif
};

/* nbt_package_verify (nbt/package.h) with a key already in memory. */
int verifyPackage(int fd, const crypto::RsaPublicKey &key, const char *appId,
                  const char *compatibility, nbt_package *out, char *error, unsigned errorSize);

} // namespace package
} // namespace nbt

#endif
