// SPDX-License-Identifier: MPL-2.0
#include "speedlock_bypass.hpp"

#include "nbt/gui/speedlock_bypass.hpp"
#include "nbt/log.h"
#include "speedlock_guard.hpp"

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef RTLD_DEFAULT
#define RTLD_DEFAULT ((void *)-2) // QNX value
#endif

namespace nbt {
namespace plugin {
namespace {

const char kSettingPath[] = "/var/opt/nbt-manager/manager/speedlock-bypass";
const char kHmiPluginLibPath[] = "/opt/hmi/ID5/lib/libhmiplugin.so";
const char kHmiServerBinPath[] = "/opt/hmi/ID5/bin/HmiMain3D";
const char kGetCacheSym[] = "_ZN9hmiplugin28getInstanceCacheByIdentifierEPKc";
const char kCacheVtableSym[] = "_ZTVN9hmiplugin20CPluginInstanceCacheE";
const char kTlsVtableSym[] = "_ZTVN9hmiplugin23CPluginInstanceCacheTLSE";
const char kMutexVtableSym[] = "_ZTV8COSMutex";
const char kMutexTakeSym[] = "_ZN8COSMutex4takeEv";
const char kMutexGiveSym[] = "_ZN8COSMutex4giveEv";
const char kServiceId[] = "IRhmiSpeedlockService";
const char kRttiServer[] = "20CRhmiSpeedlockServer";
const char kRttiProxy[] =
    "N9hmiplugin15THmiPluginProxyI20CRhmiSpeedlockServer21IRhmiSpeedlockServiceEE";
const unsigned kMaxAttempts = 30;
const uint64_t kRetryIntervalMs = 2000;

typedef void *(*GetCacheByIdFn)(const char *identifier);
typedef void (*MutexFn)(void *mutex);
typedef void (*SetSpeedlockDisabledFn)(void *service, bool disabled);

int lastDesired = -1;  // -1: unseen, 0: off, 1: on
int appliedState = -1; // -1: untouched, 0: off, 1: on
bool terminalDone = false;
unsigned attempts = 0;
uint64_t lastAttemptMs = 0;
int buildChecked = 0; // 0: unchecked, 1: allowed, -1: rejected
char buildReason[nbt::gui::kSpeedlockDetailMax] = "";

bool inLoadedModule(const void *addr) {
    Dl_info info;
    memset(&info, 0, sizeof(info));
    return addr != NULL && dladdr(const_cast<void *>(addr), &info) != 0 && info.dli_fname != NULL &&
           info.dli_fname[0] != 0;
}

const void *vtableAddressFromSym(const char *sym) {
    const void *p = dlsym(RTLD_DEFAULT, sym);
    if (!p) {
        return NULL;
    }
    return static_cast<const unsigned char *>(p) + 2 * sizeof(void *);
}

/* 1 when manager/speedlock-bypass contains exact "on\n" and passes ownership
 * and mode checks; 0 otherwise (off by default). */
int settingEnabled() {
    int flags = O_RDONLY | O_NONBLOCK;
#ifdef O_NOFOLLOW
    flags |= O_NOFOLLOW;
#endif
    const int fd = open(kSettingPath, flags);
    if (fd < 0) {
        return 0;
    }
    struct stat st;
    char text[16];
    const bool owned = !fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_uid == geteuid() &&
                       st.st_nlink == 1 && !(st.st_mode & 0077);
    ssize_t n = -1;
    if (owned) {
        do {
            n = read(fd, text, sizeof(text) - 1);
        } while (n < 0 && errno == EINTR);
    }
    close(fd);
    static const char kOn[] = "on\n";
    return n == static_cast<ssize_t>(sizeof(kOn) - 1) && !memcmp(text, kOn, sizeof(kOn) - 1) ? 1
                                                                                             : 0;
}

bool checkAllowedBuild() {
    if (buildChecked != 0) {
        return buildChecked > 0;
    }
    char pluginDigest[65];
    if (!nbt::gui::speedlockFileSha256(kHmiPluginLibPath, pluginDigest)) {
        snprintf(buildReason, sizeof(buildReason), "cannot hash libhmiplugin.so");
        buildChecked = -1;
        return false;
    }
    char serverDigest[65];
    uint64_t serverSize = 0;
    if (!nbt::gui::speedlockFileSha256(kHmiServerBinPath, serverDigest,
                                       nbt::gui::kSpeedlockServerHeadBytes, &serverSize)) {
        snprintf(buildReason, sizeof(buildReason), "cannot hash HmiMain3D");
        buildChecked = -1;
        return false;
    }
    if (!nbt::gui::speedlockBuildAllowed(pluginDigest, serverSize, serverDigest)) {
        snprintf(buildReason, sizeof(buildReason), "unverified build %.12s/%.12s", pluginDigest,
                 serverDigest);
        buildChecked = -1;
        return false;
    }
    buildChecked = 1;
    return true;
}

void reportOnce(nbt::gui::SpeedlockRuntimeState state, const char *detail, bool log) {
    (void)nbt::gui::speedlockStatusWrite(nbt::gui::kSpeedlockStatusPath, state, detail);
    if (log) {
        (void)nbt_log_open_path(NBT_LOG_PATH, "plugin");
        nbt_logf("speedlock bypass: %s", detail);
    }
}

bool verifyCacheHeader(const void *cache, const void *cacheVptr, const void *mutexVptr) {
    const uintptr_t addr = reinterpret_cast<uintptr_t>(cache);
    const nbt::gui::SpeedlockCacheLayout &layout = nbt::gui::kEvo32SpeedlockLayout;
    if (addr < layout.minValidAddr || (addr % layout.pointerAlign) != 0) {
        return false;
    }
    const void *v0 = NULL;
    const void *vm = NULL;
    memcpy(&v0, cache, sizeof(v0));
    memcpy(&vm, static_cast<const unsigned char *>(cache) + layout.mutexOffset, sizeof(vm));
    return v0 == cacheVptr && vm == mutexVptr;
}

void tryApply(bool disable, uint64_t nowMs) {
    if (!speedlockGuardAllows()) {
        terminalDone = true;
        reportOnce(nbt::gui::SpeedlockStateSkipped, "skipped (disabled after crash)", false);
        return;
    }
    if (!checkAllowedBuild()) {
        terminalDone = true;
        char msg[80];
        snprintf(msg, sizeof(msg), "skipped (%s)", buildReason);
        reportOnce(nbt::gui::SpeedlockStateSkipped, msg, true);
        return;
    }
    void *getCacheSym = dlsym(RTLD_DEFAULT, kGetCacheSym);
    void *takeSym = dlsym(RTLD_DEFAULT, kMutexTakeSym);
    void *giveSym = dlsym(RTLD_DEFAULT, kMutexGiveSym);
    const void *cacheVptr = vtableAddressFromSym(kCacheVtableSym);
    const void *tlsVptr = vtableAddressFromSym(kTlsVtableSym);
    const void *mutexVptr = vtableAddressFromSym(kMutexVtableSym);
    if (!getCacheSym || !takeSym || !giveSym || !cacheVptr || !tlsVptr || !mutexVptr) {
        terminalDone = true;
        reportOnce(nbt::gui::SpeedlockStateSkipped, "skipped (missing hmiplugin symbols)", true);
        return;
    }
    GetCacheByIdFn getCache = reinterpret_cast<GetCacheByIdFn>(getCacheSym);
    void *cache = getCache(kServiceId);
    if (!cache) {
        if (++attempts >= kMaxAttempts) {
            terminalDone = true;
            reportOnce(nbt::gui::SpeedlockStateSkipped, "skipped (service cache unavailable)",
                       true);
        }
        lastAttemptMs = nowMs;
        return;
    }
    if (!verifyCacheHeader(cache, cacheVptr, mutexVptr)) {
        terminalDone = true;
        reportOnce(nbt::gui::SpeedlockStateSkipped, "skipped (unexpected cache header)", true);
        return;
    }
    const nbt::gui::SpeedlockVerify verify = {
        cacheVptr, mutexVptr, tlsVptr, &inLoadedModule, kRttiServer, kRttiProxy,
    };
    MutexFn mutexTake = reinterpret_cast<MutexFn>(takeSym);
    MutexFn mutexGive = reinterpret_cast<MutexFn>(giveSym);
    void *mutexPtr =
        static_cast<unsigned char *>(cache) + nbt::gui::kEvo32SpeedlockLayout.mutexOffset;
    nbt::gui::SpeedlockService svc;
    mutexTake(mutexPtr);
    const nbt::gui::SpeedlockLookupResult res =
        nbt::gui::findSpeedlockService(cache, nbt::gui::kEvo32SpeedlockLayout, &verify, svc);
    mutexGive(mutexPtr);
    if (res == nbt::gui::SpeedlockNotReady) {
        if (++attempts >= kMaxAttempts) {
            terminalDone = true;
            reportOnce(nbt::gui::SpeedlockStateSkipped, "skipped (service not ready)", true);
        }
        lastAttemptMs = nowMs;
        return;
    }
    if (res != nbt::gui::SpeedlockOk) {
        terminalDone = true;
        char msg[80];
        snprintf(msg, sizeof(msg), "skipped (%s)", nbt::gui::speedlockLookupReason(res));
        reportOnce(nbt::gui::SpeedlockStateSkipped, msg, true);
        return;
    }
    speedlockGuardOpen(nowMs);
    SetSpeedlockDisabledFn setDisabled =
        reinterpret_cast<SetSpeedlockDisabledFn>(svc.setDisabledFn);
    setDisabled(svc.instance, disable);
    appliedState = disable ? 1 : 0;
    terminalDone = true;
    reportOnce(disable ? nbt::gui::SpeedlockStateApplied : nbt::gui::SpeedlockStateOff,
               disable ? "applied (on)" : "applied (off)", true);
}

} // namespace

void pollSpeedlockBypass(uint64_t nowMs) {
    speedlockGuardPoll(nowMs);
    const int desired = settingEnabled();
    if (desired != lastDesired) {
        lastDesired = desired;
        terminalDone = false;
        attempts = 0;
        lastAttemptMs = 0;
        if (desired == 0 && appliedState <= 0) {
            // Off at boot (or already restored): do not touch HmiMain3D.
            terminalDone = true;
            reportOnce(nbt::gui::SpeedlockStateOff, "off", false);
            return;
        }
    }
    if (terminalDone) {
        return;
    }
    if (lastAttemptMs != 0 && nowMs - lastAttemptMs < kRetryIntervalMs) {
        return;
    }
    tryApply(desired == 1, nowMs);
}

} // namespace plugin
} // namespace nbt
