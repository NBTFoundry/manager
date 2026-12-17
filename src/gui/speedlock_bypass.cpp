// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/speedlock_bypass.hpp"

#include "nbt/gui/phone_wake.hpp"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

namespace nbt {
namespace gui {
namespace {

const char kStatusMagic[] = "NBTSPDL1\n";

struct AllowedBuild {
    const char *hmiPluginSha256;
    uint64_t serverBinSize;
    const char *serverHeadSha256;
};

/* Verified NBTevo builds (checked by disassembly + on-car test):
 *   - libhmiplugin.so full SHA-256 (pins CPluginInstanceCache / TLS layout)
 *   - HmiMain3D file size + first-64 KiB SHA-256 (pins CRhmiSpeedlockServer
 *     vtable[4] without stalling the HMI thread hashing a 58 MiB binary) */
const AllowedBuild kAllowedBuilds[] = {
    // NBTevo ID5_2211 (F20 M140i, S810 Australia) — only build verified so far
    {
        "444cd65f74dbe98e28847433247925bcf87e7138e759c3241737b10ae16d1ad2",
        58217296u,
        "0264d5659cb71c07c675736a4c27a373efdfd6b18457926eba2b28a9ec82aa42",
    },
};

bool validPtr(const void *p, const SpeedlockCacheLayout &layout) {
    const uintptr_t addr = reinterpret_cast<uintptr_t>(p);
    return addr >= layout.minValidAddr &&
           (layout.pointerAlign <= 1 || (addr % layout.pointerAlign) == 0);
}

bool validStringPtr(const void *p, const SpeedlockCacheLayout &layout) {
    return reinterpret_cast<uintptr_t>(p) >= layout.minValidAddr;
}

const void *readPtr(const void *base, size_t offset) {
    const void *value = NULL;
    memcpy(&value, static_cast<const unsigned char *>(base) + offset, sizeof(value));
    return value;
}

const void *readPtrBefore(const void *base, size_t offset) {
    const void *value = NULL;
    memcpy(&value, static_cast<const unsigned char *>(base) - offset, sizeof(value));
    return value;
}

uint32_t readU32(const void *base, size_t offset) {
    uint32_t value = 0;
    memcpy(&value, static_cast<const unsigned char *>(base) + offset, sizeof(value));
    return value;
}

bool rttiMatches(const void *serviceVtable, const SpeedlockCacheLayout &layout,
                 const SpeedlockVerify &verify) {
    if (!verify.expectedRttiA && !verify.expectedRttiB) {
        return true;
    }
    const void *typeinfo = readPtrBefore(serviceVtable, sizeof(void *));
    if (!validPtr(typeinfo, layout) ||
        (verify.inLoadedModule && !verify.inLoadedModule(typeinfo))) {
        return false;
    }
    const void *namePtr = readPtr(typeinfo, sizeof(void *));
    if (!validStringPtr(namePtr, layout) ||
        (verify.inLoadedModule && !verify.inLoadedModule(namePtr))) {
        return false;
    }
    const char *name = static_cast<const char *>(namePtr);
    if (verify.expectedRttiA && !strncmp(name, verify.expectedRttiA, 128) &&
        !strcmp(name, verify.expectedRttiA)) {
        return true;
    }
    if (verify.expectedRttiB && !strncmp(name, verify.expectedRttiB, 128) &&
        !strcmp(name, verify.expectedRttiB)) {
        return true;
    }
    return false;
}

const char *stateToken(SpeedlockRuntimeState state) {
    switch (state) {
    case SpeedlockStateOff:
        return "off";
    case SpeedlockStateApplied:
        return "applied";
    case SpeedlockStateSkipped:
        return "skipped";
    default:
        return "unknown";
    }
}

} // namespace

SpeedlockLookupResult findSpeedlockService(const void *cache, const SpeedlockCacheLayout &layout,
                                           const SpeedlockVerify *verify, SpeedlockService &out) {
    out.instance = NULL;
    out.setDisabledFn = NULL;
    if (!validPtr(cache, layout)) {
        return SpeedlockBadCache;
    }
    const void *vptr = readPtr(cache, 0);
    if (!validPtr(vptr, layout) || (verify && verify->cacheVptr && vptr != verify->cacheVptr)) {
        return SpeedlockBadVptr;
    }
    if (verify && verify->mutexVptr) {
        const void *mutexVptr = readPtr(cache, layout.mutexOffset);
        if (!validPtr(mutexVptr, layout) || mutexVptr != verify->mutexVptr) {
            return SpeedlockBadMutexVptr;
        }
    }
    const void *buckets = readPtr(cache, layout.bucketsOffset);
    const uint32_t bucketCount = readU32(cache, layout.bucketCountOffset);
    if (!buckets || bucketCount == 0) {
        return SpeedlockNotReady;
    }
    if (!validPtr(buckets, layout)) {
        return SpeedlockBadBuckets;
    }
    if (bucketCount > layout.maxBuckets) {
        return SpeedlockBadBucketCount;
    }
    for (uint32_t i = 0; i < bucketCount; ++i) {
        const void *node = readPtr(buckets, static_cast<size_t>(i) * sizeof(void *));
        size_t hops = 0;
        while (node) {
            if (!validPtr(node, layout)) {
                return SpeedlockBadNode;
            }
            if (++hops > layout.maxChainHops) {
                return SpeedlockChainTooLong;
            }
            const void *tls = readPtr(node, layout.nodeTlsOffset);
            if (tls) {
                if (!validPtr(tls, layout)) {
                    return SpeedlockBadTls;
                }
                const void *tlsVptr = readPtr(tls, 0);
                if (!validPtr(tlsVptr, layout) ||
                    (verify && verify->tlsVptr && tlsVptr != verify->tlsVptr)) {
                    return SpeedlockBadTls;
                }
                const void *service = readPtr(tls, layout.tlsInstanceOffset);
                if (service) {
                    if (!validPtr(service, layout)) {
                        return SpeedlockBadService;
                    }
                    const void *serviceVtable = readPtr(service, 0);
                    if (!validPtr(serviceVtable, layout) ||
                        (verify && verify->inLoadedModule &&
                         !verify->inLoadedModule(serviceVtable))) {
                        return SpeedlockBadServiceVtable;
                    }
                    if (verify && !rttiMatches(serviceVtable, layout, *verify)) {
                        return SpeedlockBadServiceRtti;
                    }
                    const void *method = readPtr(serviceVtable, layout.vtableSlot * sizeof(void *));
                    if (!validStringPtr(method, layout) ||
                        (verify && verify->inLoadedModule && !verify->inLoadedModule(method))) {
                        return SpeedlockBadMethod;
                    }
                    out.instance = const_cast<void *>(service);
                    out.setDisabledFn = const_cast<void *>(method);
                    return SpeedlockOk;
                }
            }
            node = readPtr(node, layout.nodeNextOffset);
        }
    }
    return SpeedlockNotReady;
}

const char *speedlockLookupReason(SpeedlockLookupResult result) {
    switch (result) {
    case SpeedlockOk:
        return "ok";
    case SpeedlockNotReady:
        return "service not ready";
    case SpeedlockBadCache:
        return "invalid cache pointer";
    case SpeedlockBadVptr:
        return "unexpected cache vtable";
    case SpeedlockBadMutexVptr:
        return "unexpected cache mutex vtable";
    case SpeedlockBadBuckets:
        return "invalid bucket table";
    case SpeedlockBadBucketCount:
        return "bucket count out of range";
    case SpeedlockBadNode:
        return "invalid bucket node";
    case SpeedlockChainTooLong:
        return "bucket chain limit exceeded";
    case SpeedlockBadTls:
        return "unexpected TLS entry";
    case SpeedlockBadService:
        return "invalid service pointer";
    case SpeedlockBadServiceVtable:
        return "invalid service vtable";
    case SpeedlockBadServiceRtti:
        return "unexpected service type";
    case SpeedlockBadMethod:
        return "invalid service method";
    default:
        return "unknown";
    }
}

bool speedlockBuildAllowed(const char *hmiPluginDigest, uint64_t serverSize,
                           const char *serverHeadDigest) {
    if (!hmiPluginDigest || strlen(hmiPluginDigest) != 64 || !serverHeadDigest ||
        strlen(serverHeadDigest) != 64 || serverSize == 0) {
        return false;
    }
    for (size_t i = 0; i < sizeof(kAllowedBuilds) / sizeof(kAllowedBuilds[0]); ++i) {
        if (!strcmp(hmiPluginDigest, kAllowedBuilds[i].hmiPluginSha256) &&
            serverSize == kAllowedBuilds[i].serverBinSize &&
            !strcmp(serverHeadDigest, kAllowedBuilds[i].serverHeadSha256)) {
            return true;
        }
    }
    return false;
}

bool speedlockStatusWrite(const char *path, SpeedlockRuntimeState state, const char *detail) {
    const int fd = privateRecordOpen(path, true);
    if (fd < 0) {
        return false;
    }
    char text[128];
    const int n = snprintf(text, sizeof(text), "%sstate=%s\ndetail=%s\n", kStatusMagic,
                           stateToken(state), detail ? detail : "");
    if (n <= 0 || static_cast<size_t>(n) >= sizeof(text)) {
        close(fd);
        return false;
    }
    ssize_t written;
    do {
        written = write(fd, text, static_cast<size_t>(n));
    } while (written < 0 && errno == EINTR);
    const bool ok = written == n && !ftruncate(fd, n);
    return close(fd) == 0 && ok;
}

bool speedlockStatusRead(const char *path, SpeedlockRuntimeState &state, char *detail,
                         size_t detailSize) {
    const int fd = privateRecordOpen(path, false);
    if (fd < 0) {
        return false;
    }
    char text[128];
    ssize_t n;
    do {
        n = read(fd, text, sizeof(text) - 1);
    } while (n < 0 && errno == EINTR);
    if (close(fd) || n <= 0 || n >= static_cast<ssize_t>(sizeof(text) - 1) ||
        memchr(text, 0, static_cast<size_t>(n))) {
        return false;
    }
    text[n] = 0;
    const size_t magicLen = sizeof(kStatusMagic) - 1;
    if (strncmp(text, kStatusMagic, magicLen)) {
        return false;
    }
    const char *p = text + magicLen;
    if (strncmp(p, "state=", 6)) {
        return false;
    }
    p += 6;
    const char *nl = strchr(p, '\n');
    if (!nl) {
        return false;
    }
    const size_t stateLen = static_cast<size_t>(nl - p);
    if (stateLen == 3 && !memcmp(p, "off", 3)) {
        state = SpeedlockStateOff;
    } else if (stateLen == 7 && !memcmp(p, "applied", 7)) {
        state = SpeedlockStateApplied;
    } else if (stateLen == 7 && !memcmp(p, "skipped", 7)) {
        state = SpeedlockStateSkipped;
    } else {
        return false;
    }
    p = nl + 1;
    if (strncmp(p, "detail=", 7)) {
        return false;
    }
    p += 7;
    nl = strchr(p, '\n');
    if (!nl || nl[1] != 0) {
        return false;
    }
    if (detail && detailSize > 0) {
        const size_t len = static_cast<size_t>(nl - p);
        const size_t copy = len < detailSize - 1 ? len : detailSize - 1;
        memcpy(detail, p, copy);
        detail[copy] = 0;
    }
    return true;
}

} // namespace gui
} // namespace nbt
