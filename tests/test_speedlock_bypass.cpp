// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/settings_sections.hpp"
#include "nbt/gui/speedlock_bypass.hpp"
#include "nbt/gui/ui_controller.hpp"
#include "nbt/gui/view_builder.hpp"
#include "nbt/manager_settings.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

namespace {

int failures = 0;

void check(bool cond, const char *what) {
    if (!cond) {
        fprintf(stderr, "FAIL: %s\n", what);
        ++failures;
    }
}

struct FakeNode {
    void *scopeKey;
    void *tls;
    FakeNode *next;
};

struct FakeTls {
    void *vptr;
    void *pad1;
    void *instance;
};

struct FakeTypeInfo {
    void *vptr;
    const char *name;
};

struct FakeServiceVtableBlock {
    void *offsetToTop;
    const FakeTypeInfo *typeinfo;
    void *slots[6];
};

struct FakeService {
    void **vtable;
    int calls;
    bool lastDisabled;
};

struct FakeCache {
    void *vptr;
    void *mutexVptr;
    void *pad[4];
    void **buckets;
    uint32_t bucketCount;
};

void fakeSetSpeedlockDisabled(void *self, bool disabled) {
    FakeService *svc = static_cast<FakeService *>(self);
    svc->calls++;
    svc->lastDisabled = disabled;
}

const nbt::gui::SpeedlockCacheLayout kHostLayout = {
    offsetof(FakeCache, mutexVptr),
    offsetof(FakeCache, buckets),
    offsetof(FakeCache, bucketCount),
    offsetof(FakeNode, tls),
    offsetof(FakeNode, next),
    offsetof(FakeTls, instance),
    4,
    256,
    64,
    0x1000u,
    sizeof(void *),
};

const void *gRejectAddr = NULL;

bool fakeInLoadedModule(const void *addr) {
    return addr != NULL && addr != gRejectAddr;
}

void testValidAndToggle() {
    static void *cacheVtableTag = NULL;
    static void *mutexVtableTag = NULL;
    static void *tlsVtableTag = NULL;
    static void *typeinfoVtableTag = NULL;
    FakeTypeInfo ti = {&typeinfoVtableTag, "20CRhmiSpeedlockServer"};
    FakeServiceVtableBlock vtBlock;
    memset(&vtBlock, 0, sizeof(vtBlock));
    vtBlock.typeinfo = &ti;
    vtBlock.slots[4] = reinterpret_cast<void *>(&fakeSetSpeedlockDisabled);

    FakeService svc = {vtBlock.slots, 0, false};
    FakeTls tls = {&tlsVtableTag, NULL, &svc};
    FakeNode node = {reinterpret_cast<void *>(0x2000), &tls, NULL};
    void *buckets[4] = {NULL, NULL, &node, NULL};
    FakeCache cache;
    memset(&cache, 0, sizeof(cache));
    cache.vptr = &cacheVtableTag;
    cache.mutexVptr = &mutexVtableTag;
    cache.buckets = buckets;
    cache.bucketCount = 4;

    gRejectAddr = NULL;
    const nbt::gui::SpeedlockVerify verify = {
        &cacheVtableTag,
        &mutexVtableTag,
        &tlsVtableTag,
        &fakeInLoadedModule,
        "20CRhmiSpeedlockServer",
        "N9hmiplugin15THmiPluginProxyI20CRhmiSpeedlockServer21IRhmiSpeedlockServiceEE",
    };

    nbt::gui::SpeedlockService out;
    check(nbt::gui::findSpeedlockService(&cache, kHostLayout, &verify, out) ==
              nbt::gui::SpeedlockOk,
          "valid cache walk succeeds");
    check(out.instance == &svc, "found expected service instance");
    check(out.setDisabledFn == reinterpret_cast<void *>(&fakeSetSpeedlockDisabled),
          "found expected vtable[4] method");

    if (out.instance && out.setDisabledFn) {
        typedef void (*Fn)(void *, bool);
        Fn fn = reinterpret_cast<Fn>(out.setDisabledFn);
        fn(out.instance, true);
        check(svc.calls == 1 && svc.lastDisabled, "toggle on invokes setSpeedlockDisabled(true)");
        fn(out.instance, false);
        check(svc.calls == 2 && !svc.lastDisabled,
              "toggle off invokes setSpeedlockDisabled(false)");
    }

    // Proxy RTTI name must also be accepted
    ti.name = "N9hmiplugin15THmiPluginProxyI20CRhmiSpeedlockServer21IRhmiSpeedlockServiceEE";
    check(nbt::gui::findSpeedlockService(&cache, kHostLayout, &verify, out) ==
              nbt::gui::SpeedlockOk,
          "proxy RTTI name accepted");
}

void testBadLayoutsRefused() {
    static void *cacheVtableTag = NULL;
    static void *mutexVtableTag = NULL;
    static void *tlsVtableTag = NULL;
    static void *wrongVtableTag = NULL;
    static void *typeinfoVtableTag = NULL;
    nbt::gui::SpeedlockService out;

    const nbt::gui::SpeedlockVerify verify = {
        &cacheVtableTag,     &mutexVtableTag,          &tlsVtableTag,
        &fakeInLoadedModule, "20CRhmiSpeedlockServer", NULL,
    };

    check(nbt::gui::findSpeedlockService(NULL, kHostLayout, &verify, out) ==
              nbt::gui::SpeedlockBadCache,
          "null cache refused");
    check(nbt::gui::findSpeedlockService(reinterpret_cast<void *>(0x1001), kHostLayout, &verify,
                                         out) == nbt::gui::SpeedlockBadCache,
          "misaligned cache refused");

    FakeCache cache;
    memset(&cache, 0, sizeof(cache));
    cache.vptr = &wrongVtableTag;
    cache.mutexVptr = &mutexVtableTag;
    check(nbt::gui::findSpeedlockService(&cache, kHostLayout, &verify, out) ==
              nbt::gui::SpeedlockBadVptr,
          "unexpected cache vtable refused");

    cache.vptr = &cacheVtableTag;
    cache.mutexVptr = &wrongVtableTag;
    check(nbt::gui::findSpeedlockService(&cache, kHostLayout, &verify, out) ==
              nbt::gui::SpeedlockBadMutexVptr,
          "unexpected mutex vtable refused");

    cache.mutexVptr = &mutexVtableTag;
    check(nbt::gui::findSpeedlockService(&cache, kHostLayout, &verify, out) ==
              nbt::gui::SpeedlockNotReady,
          "empty buckets -> not ready");

    void *emptyBuckets[2] = {NULL, NULL};
    cache.buckets = emptyBuckets;
    cache.bucketCount = 257;
    check(nbt::gui::findSpeedlockService(&cache, kHostLayout, &verify, out) ==
              nbt::gui::SpeedlockBadBucketCount,
          "bucket count > 256 refused");

    // Cyclic bucket chain must terminate with ChainTooLong
    FakeNode cyclic = {NULL, NULL, NULL};
    cyclic.next = &cyclic;
    void *cyclicBuckets[1] = {&cyclic};
    cache.buckets = cyclicBuckets;
    cache.bucketCount = 1;
    check(nbt::gui::findSpeedlockService(&cache, kHostLayout, &verify, out) ==
              nbt::gui::SpeedlockChainTooLong,
          "cyclic bucket chain refused");

    // Bad TLS vtable refused
    FakeTypeInfo ti = {&typeinfoVtableTag, "20CRhmiSpeedlockServer"};
    FakeServiceVtableBlock vtBlock;
    memset(&vtBlock, 0, sizeof(vtBlock));
    vtBlock.typeinfo = &ti;
    vtBlock.slots[4] = reinterpret_cast<void *>(&fakeSetSpeedlockDisabled);
    FakeService svc = {vtBlock.slots, 0, false};
    FakeTls tls = {&wrongVtableTag, NULL, &svc};
    FakeNode node = {NULL, &tls, NULL};
    void *buckets[1] = {&node};
    cache.buckets = buckets;
    cache.bucketCount = 1;
    check(nbt::gui::findSpeedlockService(&cache, kHostLayout, &verify, out) ==
              nbt::gui::SpeedlockBadTls,
          "unexpected TLS vtable refused");

    // Wrong service RTTI refused
    tls.vptr = &tlsVtableTag;
    ti.name = "20CHmiOtherService";
    check(nbt::gui::findSpeedlockService(&cache, kHostLayout, &verify, out) ==
              nbt::gui::SpeedlockBadServiceRtti,
          "non-speedlock service RTTI refused");

    // Service vtable outside loaded modules refused
    ti.name = "20CRhmiSpeedlockServer";
    gRejectAddr = vtBlock.slots;
    check(nbt::gui::findSpeedlockService(&cache, kHostLayout, &verify, out) ==
              nbt::gui::SpeedlockBadServiceVtable,
          "unloaded service vtable refused");

    // Method outside loaded modules refused
    gRejectAddr = vtBlock.slots[4];
    check(nbt::gui::findSpeedlockService(&cache, kHostLayout, &verify, out) ==
              nbt::gui::SpeedlockBadMethod,
          "unloaded method pointer refused");
    gRejectAddr = NULL;
}

void testAllowlistShaAndStatus() {
    static const char kPlugin[] =
        "444cd65f74dbe98e28847433247925bcf87e7138e759c3241737b10ae16d1ad2";
    static const char kServerHead[] =
        "0264d5659cb71c07c675736a4c27a373efdfd6b18457926eba2b28a9ec82aa42";
    check(nbt::gui::speedlockBuildAllowed(kPlugin, 58217296u, kServerHead),
          "ID5_2211 plugin+server pair allowed");
    check(!nbt::gui::speedlockBuildAllowed(
              "0000000000000000000000000000000000000000000000000000000000000000", 58217296u,
              kServerHead),
          "unknown plugin digest rejected");
    check(!nbt::gui::speedlockBuildAllowed(kPlugin, 12345u, kServerHead),
          "wrong server size rejected");
    check(
        !nbt::gui::speedlockBuildAllowed(
            kPlugin, 58217296u, "ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff"),
        "wrong server head digest rejected");

    // FIPS 180-4 SHA-256("abc") + maxBytes prefix check
    char tmpl[] = "/tmp/nbt-speedlock-sha-XXXXXX";
    const int fd = mkstemp(tmpl);
    check(fd >= 0, "mkstemp for sha256 test");
    if (fd >= 0) {
        check(write(fd, "abcdef", 6) == 6, "write abcdef");
        close(fd);
        char hex[65];
        uint64_t sz = 0;
        check(nbt::gui::speedlockFileSha256(tmpl, hex, 3, &sz), "prefix sha256 succeeds");
        check(sz == 6, "full file size reported alongside prefix hash");
        check(!strcmp(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"),
              "SHA-256(abc) matches FIPS 180-4 vector");
        unlink(tmpl);
    }

    char statusPath[] = "/tmp/nbt-speedlock-status-XXXXXX";
    const int sfd = mkstemp(statusPath);
    if (sfd >= 0) {
        close(sfd);
        unlink(statusPath);
        check(nbt::gui::speedlockStatusWrite(statusPath, nbt::gui::SpeedlockStateApplied,
                                             "applied (on)"),
              "status write succeeds");
        nbt::gui::SpeedlockRuntimeState st = nbt::gui::SpeedlockStateUnknown;
        char detail[64] = "";
        check(nbt::gui::speedlockStatusRead(statusPath, st, detail, sizeof(detail)),
              "status read succeeds");
        check(st == nbt::gui::SpeedlockStateApplied && !strcmp(detail, "applied (on)"),
              "status round-trip matches");
        unlink(statusPath);
    }
}

void testUiWarningFlow() {
    nbt::gui::UiController ui;
    ui.init("en0", 8080);
    ui.queued = nbt::gui::R_NONE;
    ui.outstanding = nbt::gui::R_NONE;
    strcpy(ui.settingsApp, "manager");
    ui.settingsSection = nbt::gui::SectionMaintenance;
    memset(&ui.settings, 0, sizeof(ui.settings));
    nbt_settings_add(&ui.settings, "speedlock_bypass|App speedlock bypass|off|off,on");
    ui.go(nbt::gui::Settings);
    ui.focus = 0;

    ui.press(nbt::gui::KeySelect);
    check(ui.screen == nbt::gui::Choice, "enters Choice screen");
    ui.press(nbt::gui::KeyDown);
    ui.press(nbt::gui::KeySelect);
    check(ui.screen == nbt::gui::SpeedlockConfirm, "enabling shows SpeedlockConfirm warning");
    check(ui.focus == 0, "warning defaults to No");
    check(ui.queued == nbt::gui::R_NONE, "warning does not save before confirmation");

    nbt::gui::UiView view;
    nbt::gui::ViewBuilder::build(ui, view);
    check(view.lineCount >= 2 && view.itemCount == 2, "warning renders two lines and two choices");

    ui.press(nbt::gui::KeySelect);
    check(ui.screen == nbt::gui::Settings && ui.queued == nbt::gui::R_NONE,
          "No cancels without saving");

    ui.press(nbt::gui::KeySelect);
    ui.press(nbt::gui::KeyDown);
    ui.press(nbt::gui::KeySelect);
    ui.press(nbt::gui::KeyDown);
    ui.press(nbt::gui::KeySelect);
    check(ui.queued == nbt::gui::R_SET && !strcmp(ui.settingValue, "on"), "Enable queues R_SET on");

    strcpy(ui.settings.items[0].value, "on");
    ui.queued = nbt::gui::R_NONE;
    ui.go(nbt::gui::Settings);
    ui.focus = 0;
    ui.press(nbt::gui::KeySelect);
    ui.press(nbt::gui::KeyUp);
    ui.press(nbt::gui::KeySelect);
    check(ui.queued == nbt::gui::R_SET && !strcmp(ui.settingValue, "off"),
          "turning off saves immediately without warning");
}

} // namespace

int main() {
    testValidAndToggle();
    testBadLayoutsRefused();
    testAllowlistShaAndStatus();
    testUiWarningFlow();
    if (failures) {
        fprintf(stderr, "%d test failure(s)\n", failures);
        return 1;
    }
    return 0;
}
