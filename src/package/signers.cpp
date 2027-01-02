// SPDX-License-Identifier: MPL-2.0
#include "nbt/signers.h"

#include "nbt/apps_key.hpp"
#include "nbt/core/unique_fd.hpp"
#include "nbt/crypto/sha256.hpp"
#include "nbt/log.h"
#include "nbt/model/installed_record.hpp"
#include "nbt/package/package_verifier.hpp"
#include "nbt/storage/developer_store.hpp"
#include "nbt/util.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

bool developerId(const char *signer) {
    if (!signer || strlen(signer) != NBT_SIGNER_MAX) {
        return false;
    }
    for (size_t i = 0; i < NBT_SIGNER_MAX; ++i) {
        if (!((signer[i] >= '0' && signer[i] <= '9') || (signer[i] >= 'a' && signer[i] <= 'f'))) {
            return false;
        }
    }
    return true;
}

nbt::core::Result<nbt::crypto::RsaPublicKey> keyOf(const nbt::storage::Developer &developer) {
    return nbt::crypto::RsaPublicKey::fromDer(
        nbt::core::Span<const uint8_t>(developer.der, developer.derSize));
}

/* What the car received, for the developer to compare with their own file
 * (NBTFoundry/manager#21). Only when the package is refused, and not for a large one. */
void logPackage(int fd) {
    const off_t kLargest = 64 * 1024 * 1024;
    struct stat st;
    uint8_t bytes[4096], digest[32];
    char hex[65] = "not read";
    nbt::crypto::Sha256 sha;
    if (!fstat(fd, &st) && st.st_size <= kLargest && !lseek(fd, 0, SEEK_SET)) {
        off_t left = st.st_size;
        while (left > 0) {
            const ssize_t n = read(fd, bytes, sizeof(bytes));
            if (n <= 0 ||
                !sha.update(nbt::core::Span<const uint8_t>(bytes, static_cast<size_t>(n))).ok()) {
                break;
            }
            left -= n;
        }
        if (left || !sha.finish(nbt::core::Span<uint8_t>(digest, sizeof(digest))).ok() ||
            nbt_hex(digest, sizeof(digest), hex, sizeof(hex))) {
            strcpy(hex, "not read");
        }
        nbt_logf("signature: the package, %ld bytes, SHA-256 %s", static_cast<long>(st.st_size),
                 hex);
    }
}

} // namespace

nbt::core::Result<nbt::crypto::RsaPublicKey> nbt::package::signerKey(nbt_fs *fs,
                                                                     const char *signer) {
    typedef core::Result<crypto::RsaPublicKey> Key;
    if (!fs || !signer) {
        return Key::failure(core::Status::error(EINVAL, "invalid signer"));
    }
    if (!signer[0]) {
        return appsKey();
    }
    if (!strcmp(signer, NBT_SIGNER_MANAGER)) {
        core::UniqueFd file(nbt_fs_open(fs, NBT_FS_MANAGER_KEY, "manager", NULL, NBT_FS_READ));
        return crypto::RsaPublicKey::fromPemFd(file.get());
    }
    storage::ManagedRoot root(*fs);
    storage::DeveloperStore developers(root);
    storage::Developer developer;
    if (!developerId(signer) || !developers.find(signer, developer)) {
        return Key::failure(core::Status::error(ENOENT, "signing key removed from this car"));
    }
    return keyOf(developer);
}

int nbt_signer_find(nbt_fs *fs, int package_fd, char signer[NBT_SIGNER_MAX + 1]) {
    if (!fs || package_fd < 0 || !signer) {
        errno = EINVAL;
        return -1;
    }
    const nbt::core::Result<nbt::crypto::RsaPublicKey> apps = nbt::package::appsKey();
    if (apps.ok() && nbt::package::PackageVerifier::signedBy(package_fd, apps.value())) {
        signer[0] = 0;
        return 0;
    }
    nbt::storage::ManagedRoot root(*fs);
    nbt::storage::DeveloperStore developers(root);
    nbt::storage::Developer list[nbt::storage::DeveloperStore::kMax];
    errno = 0;
    const int count = developers.list(list);
    const int listError = errno;
    bool loaded[nbt::storage::DeveloperStore::kMax] = {};
    for (int i = 0; i < count; ++i) {
        const nbt::core::Result<nbt::crypto::RsaPublicKey> key = keyOf(list[i]);
        loaded[i] = key.ok();
        if (key.ok() && nbt::package::PackageVerifier::signedBy(package_fd, key.value())) {
            memcpy(signer, list[i].id, NBT_SIGNER_MAX + 1);
            return 0;
        }
    }
    // Refused: which step it was, without the keys themselves.
    bool all = apps.ok() && count >= 0;
    if (!apps.ok()) {
        nbt_logf("signature: the apps key cannot be loaded (%s)", apps.status().message());
    }
    if (count < 0) {
        nbt_logf("signature: developer keys not used: their folder (errno %d)", listError);
    } else if (*developers.unreadable()) {
        nbt_logf("signature: a developer key left aside, unreadable: %s", developers.unreadable());
    }
    for (int i = 0; i < count; ++i) {
        if (!loaded[i]) {
            all = false;
            nbt_logf("signature: developer key %.8s cannot be loaded", list[i].id);
        } else {
            nbt_logf("signature: not developer key %.8s's", list[i].id);
        }
    }
    logPackage(package_fd);
    errno = all ? EACCES : EIO;
    return -1;
}

int nbt_signer_name(nbt_fs *fs, const char *signer, char name[33]) {
    if (!fs || !signer || !name) {
        errno = EINVAL;
        return -1;
    }
    if (!signer[0] || !strcmp(signer, NBT_SIGNER_MANAGER)) {
        name[0] = 0;
        return 0;
    }
    nbt::storage::ManagedRoot root(*fs);
    nbt::storage::DeveloperStore developers(root);
    nbt::storage::Developer developer;
    if (!developerId(signer) || !developers.find(signer, developer)) {
        errno = ENOENT;
        return -1;
    }
    memcpy(name, developer.name, sizeof(developer.name));
    return 0;
}

int nbt_app_signer(nbt_fs *fs, const char *app, char signer[NBT_SIGNER_MAX + 1]) {
    char compat[NBT_ID_MAX + 1];
    return fs && app && signer ? nbt::model::InstalledRecord::profileRead(fs, app, compat, signer)
                               : -1;
}
