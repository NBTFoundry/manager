// SPDX-License-Identifier: MPL-2.0
/* nbt-apply-patch: a patch (PROTOCOL.md "Patch updates") applied with the
 * car's own code to the version it is for, compared with the full file it
 * stands for. A release publishes a patch only after this passed. */
#include "nbt/core/unique_fd.hpp"
#include "nbt/crypto/sha256.hpp"
#include "nbt/package.h"
#include "nbt/package/manifest_scanner.hpp"
#include "nbt/package/patch.hpp"
#include "nbt/platform/unit.hpp"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

namespace {

int fail(const char *what, const char *why) {
    fprintf(stderr, "%s: %s\n", what, why);
    return 1;
}

/* The executable of a full package, as installed, in a temporary file. */
FILE *executable(int fd, int key, const nbt_package &like, nbt_package &package) {
    char error[128];
    if (nbt_package_verify(fd, key, like.app, like.compatibility, &package, error, sizeof(error))) {
        fail("full package", error);
        return NULL;
    }
    FILE *out = tmpfile();
    if (out && nbt_package_copy_payload(fd, &package, fileno(out), NULL, NULL)) {
        fclose(out);
        out = NULL;
    }
    return out;
}

} // namespace

int main(int argc, char **argv) {
    using nbt::core::UniqueFd;
    using namespace nbt::package;
    if (!nbt::platform::selectUnitOption(argc, argv) || argc < 4 || argc > 5) {
        fprintf(stderr, "usage: nbt-apply-patch [--platform ID] PATCH PUBLIC_KEY NEW [OLD]\n");
        return 2;
    }
    UniqueFd fd(open(argv[1], O_RDONLY)), key(open(argv[2], O_RDONLY));
    UniqueFd full(open(argv[3], O_RDONLY)), old(argc > 4 ? open(argv[4], O_RDONLY) : -1);
    const nbt::core::Result<Patch> peeked = peekPatch(fd.get());
    if (!peeked.ok()) {
        return fail("patch", peeked.status().message());
    }
    const nbt::core::Result<nbt::crypto::RsaPublicKey> signer =
        PackageStream::readKey(key.get(), peeked.value().manager);
    if (!signer.ok()) {
        return fail("patch", signer.status().message());
    }
    const nbt::core::Result<Patch> verified =
        verifyPatch(fd.get(), signer.value(), peeked.value().manager);
    if (!verified.ok()) {
        return fail("patch", verified.status().message());
    }
    const Patch &patch = verified.value();
    int base = old.get();
    FILE *installed = NULL;
    if (patch.manager) {
        // Its compatibility id is not in the patch: the release's bytes are compared.
        nbt::crypto::Sha256 sha;
        unsigned char hash[32], buffer[8192];
        ssize_t count;
        while ((count = read(full.get(), buffer, sizeof(buffer))) > 0) {
            (void)sha.update(nbt::core::Span<const uint8_t>(buffer, static_cast<size_t>(count)));
        }
        if (count || !sha.finish(nbt::core::Span<uint8_t>(hash)).ok() ||
            memcmp(hash, patch.hash, sizeof(hash))) {
            return fail("patch", "of another release");
        }
    } else {
        nbt_package next, previous;
        FILE *out = executable(full.get(), key.get(), patch.target, next);
        if (!out) {
            return 1;
        }
        fclose(out);
        if (next.sequence != patch.target.sequence ||
            strcmp(next.package_id, patch.target.package_id) ||
            memcmp(next.payload_hash, patch.hash, 32) ||
            memcmp(next.assets_hash, patch.target.assets_hash, 32)) {
            return fail("patch", "of another package");
        }
        installed = executable(old.get(), key.get(), patch.target, previous);
        if (!installed) {
            return 1;
        }
        if (patch.target.assets_kept &&
            memcmp(previous.assets_hash, patch.target.assets_hash, 32)) {
            return fail("patch", "keeps asset files the old version does not have");
        }
        base = fileno(installed);
    }
    const bool based = isPatchBase(base, patch);
    const nbt::core::Status applied =
        based ? applyPatch(fd.get(), patch, base, -1)
              : nbt::core::Status::error(EINVAL, "not made from the old version");
    if (installed) {
        fclose(installed);
    }
    if (!applied.ok()) {
        return fail("patch", applied.message());
    }
    printf("app=%s\nversion=%s\nbase_size=%llu\nsize=%llu\nassets=%s\n", patch.target.app,
           patch.target.version, static_cast<unsigned long long>(patch.baseSize),
           static_cast<unsigned long long>(patch.size),
           patch.target.assets_kept   ? "kept"
           : patch.target.assets_size ? "full"
                                      : "none");
    return 0;
}
