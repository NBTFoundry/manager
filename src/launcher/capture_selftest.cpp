// SPDX-License-Identifier: MPL-2.0
/* Drives the capture shim the way the GUI and iDrive will, before the install
 * names it in starter.cfg: the GUI's own writers for the control and heartbeat
 * files, controller messages as the MOST client sends them, and a counting
 * forward target. The shim's test files are private (state/manager); iDrive's
 * /dev/shmem files are never touched. */
#include "nbt/launcher/capture_selftest.hpp"

#include "capture_selftest_run.hpp"

#include <dlfcn.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

namespace nbt {
namespace launcher {
namespace {

/* The hidden audio connection, whatever capture says: out of the table iDrive
 * reads while its holder lives (the observer build only records it), in the
 * table published as it is. */
bool routes(Run &r, bool observer) {
    const int32_t gone = 0x7ffffff0;
    const uint8_t hidden = NBT_CAPTURE_DIAG_ROUTE_HIDDEN;
    return r.table("no note", false, 2, 0) && r.published("no note") && r.route(getpid()) &&
           r.table("noted, the table", false, observer ? 2 : 1, hidden) &&
           r.published("noted, the table") &&
           r.table("noted, its row alone", true, observer ? 1 : 0, hidden) && r.route(gone) &&
           r.table("holder gone", false, 2, 0) && r.route(0) &&
           r.table("note removed", false, 2, 0);
}

/* An application's sound in the place of the driver's Bluetooth music, with
 * guidance prompts over it: iDrive reads the music throughout, and each prompt
 * begin and end. */
bool prompts(Run &r, bool observer) {
    static const uint16_t music[] = {0xc7, 0}, ours[] = {0x1d0, 0}, prompt[] = {0x1d0, 0x58},
                          reads[] = {0xc7, 0x58};
    return r.told("music", music, music, observer) && r.route(getpid()) &&
           r.told("sound over the music", ours, NULL, observer) &&
           r.told("prompt", prompt, reads, observer) &&
           r.told("prompt over", ours, music, observer) &&
           r.told("second prompt", prompt, reads, observer) &&
           r.told("second prompt over", ours, music, observer) &&
           r.told("music again", music, music, observer) && r.route(0);
}

bool scenario(Run &r, bool observer) {
    const pid_t self = getpid();
    const uint8_t held = observer ? NBT_CAPTURE_DIAG_OBSERVE : NBT_CAPTURE_DIAG_SUPPRESS;
    const int32_t gone = 0x7ffffff0; // no such process: a GUI that died
    return r.expect("capture off", Knob, 0, true, true, 0) &&
           // On with a fresh heartbeat: knob and BACK held (observer: recorded only).
           r.control(NBT_CAPTURE_ON, 2, self) && r.beat(self) &&
           r.expect("on, knob", Knob, 0, true, observer, held) &&
           r.expect("on, BACK pressed", Back, 1, true, observer, held) &&
           r.expect("on, BACK released", Back, 0, true, observer, held) &&
           // Favourite keys: presses and releases alike, or iDrive runs the favourite.
           r.expect("on, favourite pressed", Favourite, 1, true, observer, held) &&
           r.expect("on, favourite released", Favourite, 0, true, observer, held) &&
           r.expect("on, another client", Knob, 0, false, true, 0) &&
           // BACK goes down captured, and its release is never seen captured.
           r.expect("on, BACK pressed again", Back, 1, true, observer, held) &&
           // No heartbeat for 1.5 s: released.
           (g_now += NBT_CAPTURE_DEFAULT_WATCHDOG_MS, true) &&
           r.expect("heartbeat stopped", Knob, 0, true, true, 0xff) &&
           // ... and the BACK pressed before stops counting toward the escape.
           r.saw(NBT_CAPTURE_DIAG_HOLD_DROPPED, "heartbeat stopped") && r.beat(self) &&
           // Switched off by the GUI: released.
           r.control(NBT_CAPTURE_OFF, 3, self) && r.beat(self) &&
           r.expect("switched off", Knob, 0, true, true, 0xff) &&
           // On again more than 5 s after that BACK: still held, no escape.
           (g_now += NBT_CAPTURE_ESCAPE_HOLD_MS, true) &&
           // Then BACK held 5 s: the escape releases this generation.
           r.control(NBT_CAPTURE_ON, 4, self) && r.beat(self) &&
           r.expect("on again", Knob, 0, true, observer, held) &&
           r.expect("BACK held", Back, 1, true, observer, held) &&
           (g_now += NBT_CAPTURE_ESCAPE_HOLD_MS, true) && r.beat(self) &&
           // The release that completes the escape is itself held back by the active build.
           r.expect("BACK released after 5 s", Back, 0, true, observer,
                    observer ? NBT_CAPTURE_DIAG_OBSERVE : NBT_CAPTURE_DIAG_ESCAPE) &&
           // Re-read with capture still on: the escape stays for this generation.
           (g_now += NBT_CAPTURE_CACHE_MS, true) && r.beat(self) &&
           r.expect("after the escape", Knob, 0, true, true, NBT_CAPTURE_DIAG_OBSERVE) &&
           // A record from a GUI that no longer exists: released.
           r.control(NBT_CAPTURE_ON, 5, gone) && r.beat(gone) &&
           r.expect("GUI gone", Knob, 0, true, true, 0xff) && routes(r, observer) &&
           prompts(r, observer);
}

} // namespace

int captureSelfTest(const char *shim, const char *dir, char *detail, size_t size, bool *observer) {
    detail[0] = 0;
    void *library = dlopen(shim, RTLD_NOW | RTLD_LOCAL);
    if (!library) {
        const char *why = dlerror();
        snprintf(detail, size, "dlopen: %s", why ? why : "failed");
        return -1;
    }
    BeginFn begin = NULL;
    DsiFn dsi = NULL;
    void *b = dlsym(library, "nbt_capture_selftest_begin");
    void *d = dlsym(library, "DSIClientDataResponse");
    memcpy(&begin, &b, sizeof(begin));
    memcpy(&dsi, &d, sizeof(dsi));
    Run run(dsi, dir, detail, size);
    run.cleanup();
    int mode = 0;
    int rc = -1;
    if (!begin || !dsi) {
        snprintf(detail, size, "the shim has no self-test entry");
    } else if (begin(dir, &forwardCounted, &clockNow, &mode)) {
        snprintf(detail, size, "the shim refused the self-test");
    } else if (scenario(run, mode != 0)) {
        *observer = mode != 0;
        rc = 0;
    }
    run.cleanup();
    // Not closed: the shim keeps its once-only state and mapping for the process's life.
    return rc;
}

} // namespace launcher
} // namespace nbt
