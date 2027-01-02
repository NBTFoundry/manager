// SPDX-License-Identifier: MPL-2.0
#include "nbt/apps_key.hpp"

#include "nbt/core/unique_fd.hpp"

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>

#include "apps-key.inc"

namespace nbt {
namespace package {

core::Result<crypto::RsaPublicKey> appsKey() {
#ifdef NBT_TESTING
    const char *path = getenv("NBT_TEST_APPS_KEY");
    if (path && *path) {
        core::UniqueFd file(open(path, O_RDONLY));
        return crypto::RsaPublicKey::fromPemFd(file.get());
    }
#endif
    const size_t size = sizeof(kAppsKeyPem) - 1;
    if (!size) {
        return core::Result<crypto::RsaPublicKey>::failure(
            core::Status::error(ENOENT, "no apps key in this manager"));
    }
    return crypto::RsaPublicKey::fromPem(core::Span<const char>(kAppsKeyPem, size));
}

} // namespace package
} // namespace nbt
