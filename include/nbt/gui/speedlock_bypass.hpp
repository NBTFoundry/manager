// SPDX-License-Identifier: MPL-2.0
/* Pure RHMI speedlock cache walker, known-build allowlist, and runtime state
 * record shared between the in-process iDrive plugin, self-test, and host
 * unit tests. STL-free and heap-free so it can link directly into plugin/. */
#ifndef NBT_GUI_SPEEDLOCK_BYPASS_HPP
#define NBT_GUI_SPEEDLOCK_BYPASS_HPP

#include <stddef.h>
#include <stdint.h>

namespace nbt {
namespace gui {

static const char kSpeedlockStatusPath[] = "/dev/shmem/nbt-manager.speedlock";
static const size_t kSpeedlockDetailMax = 64;
static const size_t kSpeedlockServerHeadBytes = 65536;

struct SpeedlockCacheLayout {
    size_t mutexOffset;
    size_t bucketsOffset;
    size_t bucketCountOffset;
    size_t nodeTlsOffset;
    size_t nodeNextOffset;
    size_t tlsInstanceOffset;
    size_t vtableSlot;
    size_t maxBuckets;
    size_t maxChainHops;
    uintptr_t minValidAddr;
    size_t pointerAlign;
};

/* Verified on NBTevo ID5_2211 (QNX 6.5 ARMv7 / GCC 4.4.2 libstdc++):
 *   CPluginInstanceCache:    COSMutex at +0x04, buckets at +0x18, bucket_count at +0x1c
 *   unordered_map node:      tls at +0x04, next at +0x08
 *   CPluginInstanceCacheTLS: m_instance at +0x08
 *   IRhmiSpeedlockService:   vtable[4] (+0x10) = setSpeedlockDisabled(bool) */
static const SpeedlockCacheLayout kEvo32SpeedlockLayout = {
    0x04, 0x18, 0x1c, 0x04, 0x08, 0x08, 4, 256, 64, 0x10000u, 4,
};

/* Optional runtime pointer checks supplied by the plugin (vtable pointers from
 * dlsym, loaded-module membership from dladdr, and Itanium RTTI type names). */
struct SpeedlockVerify {
    const void *cacheVptr;
    const void *mutexVptr;
    const void *tlsVptr;
    bool (*inLoadedModule)(const void *addr);
    const char *expectedRttiA;
    const char *expectedRttiB;
};

enum SpeedlockLookupResult {
    SpeedlockOk = 0,
    SpeedlockNotReady,
    SpeedlockBadCache,
    SpeedlockBadVptr,
    SpeedlockBadMutexVptr,
    SpeedlockBadBuckets,
    SpeedlockBadBucketCount,
    SpeedlockBadNode,
    SpeedlockChainTooLong,
    SpeedlockBadTls,
    SpeedlockBadService,
    SpeedlockBadServiceVtable,
    SpeedlockBadServiceRtti,
    SpeedlockBadMethod,
};

struct SpeedlockService {
    void *instance;
    void *setDisabledFn;
};

/* Walks a CPluginInstanceCache object using `layout` and optional `verify`
 * checks before returning the IRhmiSpeedlockService* and its vtable[vtableSlot]
 * function pointer. */
SpeedlockLookupResult findSpeedlockService(const void *cache, const SpeedlockCacheLayout &layout,
                                           const SpeedlockVerify *verify, SpeedlockService &out);

const char *speedlockLookupReason(SpeedlockLookupResult result);

/* True iff the pair (libhmiplugin.so full SHA-256, CRhmiSpeedlockServer binary
 * file size + first-64 KiB SHA-256) matches a verified NBTevo build. */
bool speedlockBuildAllowed(const char *hmiPluginDigest, uint64_t serverSize,
                           const char *serverHeadDigest);

/* Computes the lowercase hex SHA-256 of `path` (or its first `maxBytes` when
 * non-zero) using stack memory only (no OpenSSL, no heap). Writes the full
 * file size into `*fileSizeOut` when non-null. Returns true on success. */
bool speedlockFileSha256(const char *path, char hexDigest[65], size_t maxBytes = 0,
                         uint64_t *fileSizeOut = NULL);

enum SpeedlockRuntimeState {
    SpeedlockStateUnknown = 0,
    SpeedlockStateOff,
    SpeedlockStateApplied,
    SpeedlockStateSkipped,
};

bool speedlockStatusWrite(const char *path, SpeedlockRuntimeState state, const char *detail);
bool speedlockStatusRead(const char *path, SpeedlockRuntimeState &state, char *detail,
                         size_t detailSize);

} // namespace gui
} // namespace nbt

#endif
