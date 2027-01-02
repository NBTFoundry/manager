// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_APPS_KEY_HPP
#define NBT_APPS_KEY_HPP

#include "nbt/core/status.hpp"
#include "nbt/crypto/rsa_public_key.hpp"

namespace nbt {
namespace package {

/* The apps key: the one public key every application package is signed with,
 * new applications and updates alike. It is bundled with the manager:
 * compiled into its binaries (tools/embed_key.py), so the manager release's
 * signature covers it and a manager update can replace it. Fails with ENOENT
 * when the build bundled none. NBT_TESTING builds read the file
 * NBT_TEST_APPS_KEY names instead. */
core::Result<crypto::RsaPublicKey> appsKey();

} // namespace package
} // namespace nbt

#endif
