// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PACKAGE_PATCH_HPP
#define NBT_PACKAGE_PATCH_HPP

/* NBTDLT1, an update as a patch of the installed version (PROTOCOL.md "Patch
 * updates"): the signed description, the update's own signed manifest, the
 * new file in segments compressed against the installed one, and its asset
 * archive when that changed. It only ever gives the very file the update's
 * full package holds; a car that cannot use one asks for that package. */

#include "nbt/core/status.hpp"
#include "nbt/crypto/rsa_public_key.hpp"
#include "nbt/package.h"

#include <stdint.h>
#include <sys/types.h>

namespace nbt {
namespace package {

/* What a segment gives (all but the last) and the most of the installed file
 * it reads: with zstd's own state, the memory a patch takes. */
const uint64_t kPatchSegment = 4u * 1024u * 1024u;
const uint32_t kPatchBaseMax = 8u * 1024u * 1024u;
/* nbt_package.compression of a patch's executable: no plain decoder takes it. */
const uint8_t kCompressionPatch = 2;

struct Patch {
    /* An application's update, as its full package's manifest says; the
     * payload fields name the bytes in the patch, so the package's asset
     * reader works on it. For NBT Manager only app and version. */
    nbt_package target;
    bool manager;
    /* The installed file it applies to; NBT Manager's may name none (size 0):
     * the whole release, compressed. */
    uint64_t baseSize;
    unsigned char baseHash[32];
    /* The file it gives. */
    uint64_t size;
    unsigned char hash[32];
    uint64_t headSize; // the update's own header, manifest and signature, just before them
    off_t segments;    // where they start in the patch
    uint64_t segmentsSize;
    /* target.assets_kept: the installed asset files' tree digest
     * (nbt/storage/asset_tree.hpp). */
    unsigned char assetsTree[32];
};

/* Whether the file starts as a patch does. */
bool isPatch(int fd);
/* What a patch says it is, its signature not checked: only to choose what to
 * check it against. */
core::Result<Patch> peekPatch(int fd);
/* Checks a patch against the key of what it updates: its signature, the digest
 * of every byte after it and, for an application, its package's signature. */
core::Result<Patch> verifyPatch(int fd, const crypto::RsaPublicKey &key, bool managerKey);
/* Whether the file is the very one the patch was made from (any, for a patch
 * that names none). Reads it whole. */
bool isPatchBase(int baseFd, const Patch &patch);
/* The new file, made from a verified patch and the installed file, to
 * outputFd (-1: tried only): its size and digest checked, and that an
 * application's is a program. `progress` is told the patch's bytes used. */
core::Status applyPatch(int fd, const Patch &patch, int baseFd, int outputFd,
                        void (*progress)(void *, uint64_t) = NULL, void *context = NULL);
/* The application's full package, to outputFd, when that holds its executable
 * uncompressed and no asset files (package.py --compress none): the caller
 * verifies it as any package, which refuses what another kind gives. */
core::Status patchedPackage(int fd, const Patch &patch, int baseFd, int outputFd);

} // namespace package
} // namespace nbt

#endif
