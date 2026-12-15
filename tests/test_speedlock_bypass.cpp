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
    void *pad0;
    void *pad1;
    void *instance;
};

struct FakeService {
    void **vptr;
    bool disabled;
    int calls;
};

struct FakeCache {
    void *vptr;
    void *pad1;
    void *pad2;
    FakeNode **buckets;
    uint32_t bucketCount;
};

void fakeSetDisabled(void *self, bool disabled) {
    FakeService *svc = static_cast<FakeService *>(self);
    svc->disabled = disabled;
    ++svc->calls;
}

nbt::gui::SpeedlockCacheLayout hostLayout() {
    nbt::gui::SpeedlockCacheLayout l;
    l.bucketsOffset = offsetof(FakeCache, buckets);
    l.bucketCountOffset = offsetof(FakeCache, bucketCount);
    l.nodeTlsOffset = offsetof(FakeNode, tls);
    l.nodeNextOffset = offsetof(FakeNode, next);
    l.tlsInstanceOffset = offsetof(FakeTls, instance);
    l.vtableSlot = 4;
    l.maxBuckets = 1024;
    l.maxChainHops = 8;
    l.minValidAddr = 0x1000u;
    l.pointerAlign = sizeof(void *);
    return l;
}

void testValidAndToggle() {
    const nbt::gui::SpeedlockCacheLayout layout = hostLayout();
    void *dummyVtable[6] = {};
    void *svcVtable[6] = {};
    svcVtable[4] = reinterpret_cast<void *>(&fakeSetDisabled);

    FakeService svc = {svcVtable, false, 0};
    FakeTls emptyTls = {NULL, NULL, NULL};
    FakeTls liveTls = {NULL, NULL, &svc};
    FakeNode n2 = {&svc, &liveTls, NULL};
    FakeNode n1 = {&svc, &emptyTls, &n2};
    FakeNode *buckets[4] = {NULL, NULL, &n1, NULL};
    FakeCache cache = {dummyVtable, NULL, NULL, buckets, 4};

    nbt::gui::SpeedlockService out;
    check(nbt::gui::findSpeedlockService(&cache, layout, out) == nbt::gui::SpeedlockOk,
          "valid multi-bucket chained cache succeeds");
    check(out.instance == &svc, "returns live service pointer");
    check(out.setDisabledFn == svcVtable[4], "returns vtable[4] method pointer");

    typedef void (*SetFn)(void *, bool);
    SetFn fn = reinterpret_cast<SetFn>(out.setDisabledFn);
    fn(out.instance, true);
    check(svc.disabled && svc.calls == 1, "setSpeedlockDisabled(true) invoked");
    fn(out.instance, false);
    check(!svc.disabled && svc.calls == 2, "setSpeedlockDisabled(false) restores state");
}

void testBadLayoutsRefused() {
    const nbt::gui::SpeedlockCacheLayout layout = hostLayout();
    void *dummyVtable[6] = {};
    void *svcVtable[6] = {};
    svcVtable[4] = reinterpret_cast<void *>(&fakeSetDisabled);
    FakeService svc = {svcVtable, false, 0};
    FakeTls liveTls = {NULL, NULL, &svc};
    FakeNode node = {&svc, &liveTls, NULL};
    FakeNode *buckets[2] = {&node, NULL};
    FakeCache cache = {dummyVtable, NULL, NULL, buckets, 2};
    nbt::gui::SpeedlockService out;

    check(nbt::gui::findSpeedlockService(NULL, layout, out) == nbt::gui::SpeedlockBadCache,
          "null cache refused");
    check(nbt::gui::findSpeedlockService(reinterpret_cast<const char *>(&cache) + 1, layout, out) ==
              nbt::gui::SpeedlockBadCache,
          "misaligned cache refused");

    cache.vptr = NULL;
    check(nbt::gui::findSpeedlockService(&cache, layout, out) == nbt::gui::SpeedlockBadVptr,
          "null cache vptr refused");
    cache.vptr = dummyVtable;

    cache.buckets = NULL;
    check(nbt::gui::findSpeedlockService(&cache, layout, out) == nbt::gui::SpeedlockBadBuckets,
          "null buckets refused");
    cache.buckets = reinterpret_cast<FakeNode **>(reinterpret_cast<uintptr_t>(buckets) + 1);
    check(nbt::gui::findSpeedlockService(&cache, layout, out) == nbt::gui::SpeedlockBadBuckets,
          "misaligned buckets refused");
    cache.buckets = buckets;

    cache.bucketCount = 0;
    check(nbt::gui::findSpeedlockService(&cache, layout, out) == nbt::gui::SpeedlockBadBucketCount,
          "zero bucket count refused");
    cache.bucketCount = static_cast<uint32_t>(layout.maxBuckets + 1);
    check(nbt::gui::findSpeedlockService(&cache, layout, out) == nbt::gui::SpeedlockBadBucketCount,
          "excessive bucket count refused");
    cache.bucketCount = 2;

    // Misaligned node
    buckets[0] = reinterpret_cast<FakeNode *>(reinterpret_cast<uintptr_t>(&node) + 1);
    check(nbt::gui::findSpeedlockService(&cache, layout, out) == nbt::gui::SpeedlockBadNode,
          "misaligned node refused");

    // Cyclic chain must hit ChainTooLong
    FakeTls emptyTls = {NULL, NULL, NULL};
    FakeNode loop = {&svc, &emptyTls, NULL};
    loop.next = &loop;
    buckets[0] = &loop;
    check(nbt::gui::findSpeedlockService(&cache, layout, out) == nbt::gui::SpeedlockChainTooLong,
          "cyclic bucket chain refused");
    buckets[0] = &node;

    // Misaligned TLS
    node.tls = reinterpret_cast<char *>(&liveTls) + 1;
    check(nbt::gui::findSpeedlockService(&cache, layout, out) == nbt::gui::SpeedlockBadTls,
          "misaligned TLS refused");
    node.tls = &liveTls;

    // Empty TLS returns NotReady (retryable)
    liveTls.instance = NULL;
    check(nbt::gui::findSpeedlockService(&cache, layout, out) == nbt::gui::SpeedlockNotReady,
          "empty TLS returns NotReady");
    liveTls.instance = &svc;

    // Misaligned service, null vtable, null vtable[4]
    liveTls.instance = reinterpret_cast<char *>(&svc) + 1;
    check(nbt::gui::findSpeedlockService(&cache, layout, out) == nbt::gui::SpeedlockBadService,
          "misaligned service refused");
    liveTls.instance = &svc;

    svc.vptr = NULL;
    check(nbt::gui::findSpeedlockService(&cache, layout, out) ==
              nbt::gui::SpeedlockBadServiceVtable,
          "null service vtable refused");
    svc.vptr = svcVtable;

    svcVtable[4] = NULL;
    check(nbt::gui::findSpeedlockService(&cache, layout, out) == nbt::gui::SpeedlockBadMethod,
          "null vtable[4] method refused");
}

void testAllowlistShaAndStatus() {
    check(nbt::gui::speedlockHmiPluginAllowed(
              "444cd65f74dbe98e28847433247925bcf87e7138e759c3241737b10ae16d1ad2"),
          "verified ID5_2211 libhmiplugin.so hash allowed");
    check(!nbt::gui::speedlockHmiPluginAllowed(
              "0000000000000000000000000000000000000000000000000000000000000000"),
          "unknown libhmiplugin.so hash rejected");
    check(!nbt::gui::speedlockHmiPluginAllowed("short"), "short hash rejected");

    char tmpl[] = "/tmp/nbt-speedlock-test-XXXXXX";
    const int fd = mkstemp(tmpl);
    check(fd >= 0, "temp file created");
    if (fd >= 0) {
        check(write(fd, "abc", 3) == 3, "wrote test bytes");
        close(fd);
        char hex[65] = "";
        check(nbt::gui::speedlockFileSha256(tmpl, hex), "speedlockFileSha256 succeeded");
        check(!strcmp(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"),
              "SHA-256('abc') matches FIPS 180-4 vector");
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

    // Enter Choice, move to "on" (index 1), press Select -> must show SpeedlockConfirm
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

    // Pressing No cancels back to Settings without queuing R_SET
    ui.press(nbt::gui::KeySelect);
    check(ui.screen == nbt::gui::Settings && ui.queued == nbt::gui::R_NONE,
          "No cancels without saving");

    // Confirming Enable queues R_SET with "on"
    ui.press(nbt::gui::KeySelect);
    ui.press(nbt::gui::KeyDown);
    ui.press(nbt::gui::KeySelect);
    ui.press(nbt::gui::KeyDown);
    ui.press(nbt::gui::KeySelect);
    check(ui.queued == nbt::gui::R_SET && !strcmp(ui.settingValue, "on"), "Enable queues R_SET on");

    // Turning off when already on skips warning and queues R_SET "off" directly
    strcpy(ui.settings.items[0].value, "on");
    ui.queued = nbt::gui::R_NONE;
    ui.go(nbt::gui::Settings);
    ui.focus = 0;
    ui.press(nbt::gui::KeySelect);
    ui.press(nbt::gui::KeyUp); // move from "on" (1) to "off" (0)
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
