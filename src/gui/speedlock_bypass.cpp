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

/* Verified libhmiplugin.so SHA-256 digests whose CPluginInstanceCache layout
 * matches kEvo32SpeedlockLayout (checked by disassembly + on-car test). */
const char *const kAllowedHmiPluginHashes[] = {
    // NBTevo ID5_2211 (F20 M140i, S810 Australia)
    "444cd65f74dbe98e28847433247925bcf87e7138e759c3241737b10ae16d1ad2",
};

bool validPtr(const void *p, const SpeedlockCacheLayout &layout) {
    const uintptr_t addr = reinterpret_cast<uintptr_t>(p);
    return addr >= layout.minValidAddr &&
           (layout.pointerAlign <= 1 || (addr % layout.pointerAlign) == 0);
}

const void *readPtr(const void *base, size_t offset) {
    const void *value = NULL;
    memcpy(&value, static_cast<const unsigned char *>(base) + offset, sizeof(value));
    return value;
}

uint32_t readU32(const void *base, size_t offset) {
    uint32_t value = 0;
    memcpy(&value, static_cast<const unsigned char *>(base) + offset, sizeof(value));
    return value;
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
                                           SpeedlockService &out) {
    out.instance = NULL;
    out.setDisabledFn = NULL;
    if (!validPtr(cache, layout)) {
        return SpeedlockBadCache;
    }
    const void *cacheVptr = readPtr(cache, 0);
    if (!validPtr(cacheVptr, layout)) {
        return SpeedlockBadVptr;
    }
    const void *buckets = readPtr(cache, layout.bucketsOffset);
    if (!validPtr(buckets, layout)) {
        return SpeedlockBadBuckets;
    }
    const uint32_t bucketCount = readU32(cache, layout.bucketCountOffset);
    if (bucketCount == 0 || bucketCount > layout.maxBuckets) {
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
                const void *svc = readPtr(tls, layout.tlsInstanceOffset);
                if (svc) {
                    if (!validPtr(svc, layout)) {
                        return SpeedlockBadService;
                    }
                    const void *vptr = readPtr(svc, 0);
                    if (!validPtr(vptr, layout)) {
                        return SpeedlockBadServiceVtable;
                    }
                    const void *fn = readPtr(vptr, layout.vtableSlot * sizeof(void *));
                    if (!validPtr(fn, layout)) {
                        return SpeedlockBadMethod;
                    }
                    out.instance = const_cast<void *>(svc);
                    out.setDisabledFn = const_cast<void *>(fn);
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
        return "invalid cache vtable";
    case SpeedlockBadBuckets:
        return "invalid buckets pointer";
    case SpeedlockBadBucketCount:
        return "bucket count out of range";
    case SpeedlockBadNode:
        return "invalid bucket node";
    case SpeedlockChainTooLong:
        return "bucket chain too long";
    case SpeedlockBadTls:
        return "invalid TLS entry";
    case SpeedlockBadService:
        return "invalid service pointer";
    case SpeedlockBadServiceVtable:
        return "invalid service vtable";
    case SpeedlockBadMethod:
        return "invalid vtable method";
    }
    return "unknown";
}

bool speedlockHmiPluginAllowed(const char *hexDigest) {
    if (!hexDigest || strlen(hexDigest) != 64) {
        return false;
    }
    for (size_t i = 0; i < sizeof(kAllowedHmiPluginHashes) / sizeof(kAllowedHmiPluginHashes[0]);
         ++i) {
        if (!strcmp(hexDigest, kAllowedHmiPluginHashes[i])) {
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
