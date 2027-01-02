// SPDX-License-Identifier: MPL-2.0
#include "nbt/crypto/rsa_public_key.hpp"

#include "nbt/crypto/sha256.hpp"
#include "nbt/package.h"
#include "nbt/util.h"

#include <errno.h>
#include <openssl/bn.h>
#include <openssl/objects.h>
#include <openssl/pem.h>
#include <openssl/rsa.h>
#include <openssl/x509.h>
#include <string.h>
#include <unistd.h>

namespace nbt {
namespace crypto {
namespace {

bool strong(RSA *key) {
    const BIGNUM *n = NULL, *e = NULL;
#if OPENSSL_VERSION_NUMBER >= 0x10100000L
    RSA_get0_key(key, &n, &e, NULL);
#else
    n = key->n;
    e = key->e;
#endif
    return n && e && BN_num_bits(n) == 3072 && BN_is_word(e, 65537) &&
           RSA_size(key) == NBT_SIGNATURE_SIZE;
}

} // namespace

core::Result<RsaPublicKey> RsaPublicKey::fromDer(core::Span<const uint8_t> der) {
    if (!der.data() || !der.size() || der.size() > kDerMax) {
        return core::Result<RsaPublicKey>::failure(
            core::Status::error(EINVAL, "invalid RSA-3072 public key"));
    }
    const unsigned char *cursor = der.data();
    RSA *key = d2i_RSA_PUBKEY(NULL, &cursor, static_cast<long>(der.size()));
    if (!key || cursor != der.data() + der.size() || !strong(key)) {
        if (key) {
            RSA_free(key);
        }
        return core::Result<RsaPublicKey>::failure(
            core::Status::error(EINVAL, "invalid RSA-3072 public key"));
    }
    RsaPublicKey result(key);
    uint8_t again[kDerMax];
    size_t size = 0;
    if (!result.der(core::Span<uint8_t>(again, sizeof(again)), &size).ok() || size != der.size() ||
        memcmp(again, der.data(), size)) {
        return core::Result<RsaPublicKey>::failure(
            core::Status::error(EINVAL, "public key is not canonical DER"));
    }
    return core::Result<RsaPublicKey>::success(static_cast<RsaPublicKey &&>(result));
}

core::Result<RsaPublicKey> RsaPublicKey::fromPem(core::Span<const char> pem) {
    BIO *text = pem.data() && pem.size() && pem.size() <= kPemMax
                    ? BIO_new_mem_buf(const_cast<char *>(pem.data()), static_cast<int>(pem.size()))
                    : NULL;
    RSA *key = text ? PEM_read_bio_RSA_PUBKEY(text, NULL, NULL, NULL) : NULL;
    if (text) {
        BIO_free(text);
    }
    const bool valid = key && RSA_size(key) == NBT_SIGNATURE_SIZE
#if OPENSSL_VERSION_NUMBER >= 0x10100000L
                       && RSA_bits(key) == 3072;
#else
                       && key->n && BN_num_bits(key->n) == 3072;
#endif
    if (!valid) {
        if (key) {
            RSA_free(key);
        }
        return core::Result<RsaPublicKey>::failure(
            core::Status::error(EINVAL, "invalid RSA-3072 public key"));
    }
    return core::Result<RsaPublicKey>::success(RsaPublicKey(key));
}

core::Result<RsaPublicKey> RsaPublicKey::fromPemFd(int fd) {
    if (fd < 0 || lseek(fd, 0, SEEK_SET) < 0) {
        return core::Result<RsaPublicKey>::failure(
            core::Status::fromErrno("cannot seek public key"));
    }
    char text[kPemMax];
    size_t size = 0;
    while (size < sizeof(text)) {
        const ssize_t count = read(fd, text + size, sizeof(text) - size);
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count < 0) {
            return core::Result<RsaPublicKey>::failure(
                core::Status::fromErrno("cannot open public key"));
        }
        if (!count) {
            break;
        }
        size += static_cast<size_t>(count);
    }
    return fromPem(core::Span<const char>(text, size));
}

RsaPublicKey::~RsaPublicKey() {
    if (key_) {
        RSA_free(key_);
    }
}

RsaPublicKey::RsaPublicKey(RsaPublicKey &&other) : key_(other.key_) {
    other.key_ = NULL;
}

RsaPublicKey &RsaPublicKey::operator=(RsaPublicKey &&other) {
    if (this != &other) {
        if (key_) {
            RSA_free(key_);
        }
        key_ = other.key_;
        other.key_ = NULL;
    }
    return *this;
}

core::Status RsaPublicKey::verifySha256(core::Span<const uint8_t> digest,
                                        core::Span<const uint8_t> signature) const {
    if (!key_ || digest.size() != SHA256_DIGEST_LENGTH || signature.size() != NBT_SIGNATURE_SIZE) {
        return core::Status::error(EINVAL, "invalid signature input");
    }
    if (RSA_verify(NID_sha256, digest.data(), static_cast<unsigned>(digest.size()),
                   const_cast<unsigned char *>(signature.data()),
                   static_cast<unsigned>(signature.size()), key_) != 1) {
        return core::Status::error(EACCES, "invalid signature");
    }
    return core::Status();
}

core::Status RsaPublicKey::der(core::Span<uint8_t> output, size_t *size) const {
    if (!key_ || !output.data() || !size) {
        return core::Status::error(EINVAL, "invalid public key output");
    }
    const int needed = i2d_RSA_PUBKEY(key_, NULL);
    if (needed <= 0 || static_cast<size_t>(needed) > output.size()) {
        return core::Status::error(ERANGE, "public key too large");
    }
    unsigned char *cursor = output.data();
    if (i2d_RSA_PUBKEY(key_, &cursor) != needed) {
        return core::Status::error(EIO, "cannot encode public key");
    }
    *size = static_cast<size_t>(needed);
    return core::Status();
}

core::Status RsaPublicKey::id(char output[65]) const {
    uint8_t bytes[kDerMax], digest[32];
    size_t size = 0;
    core::Status status = der(core::Span<uint8_t>(bytes, sizeof(bytes)), &size);
    if (!status.ok()) {
        return status;
    }
    Sha256 sha;
    if (!sha.update(core::Span<const uint8_t>(bytes, size)).ok() ||
        !sha.finish(core::Span<uint8_t>(digest, sizeof(digest))).ok() ||
        nbt_hex(digest, sizeof(digest), output, 65)) {
        return core::Status::error(EIO, "cannot hash public key");
    }
    return core::Status();
}

} // namespace crypto
} // namespace nbt
