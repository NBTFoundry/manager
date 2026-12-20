// SPDX-License-Identifier: MPL-2.0
/* The self test's checks the worker makes itself (docs/self-test.md): the
 * manager's own state, and the crash report the guest's end must leave. */
#include "nbt/worker/self_test_rows.hpp"

#include "nbt/core/unique_fd.hpp"
#include "nbt/display/wal.hpp"
#include "nbt/launcher/plugin_status.hpp"
#include "nbt/launcher/shim_trial.hpp"
#include "nbt/log/crash_report.hpp"
#include "nbt/log/head_unit.hpp"
#include "nbt/platform/unit.hpp"
#include "nbt/process/audio_mixer.hpp"
#include "nbt/process/runner_path.hpp"
#include "nbt/storage/files_root.hpp"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/statvfs.h>
#include <unistd.h>

namespace nbt {
namespace worker {
namespace {

const uint64_t kMiB = 1024 * 1024;
/* `crash`: the guest ends with the status a crash has, once its report is
 * written (apps/selftest/main.cpp), so its host must have written a crash
 * report; the other forms must have none. The reports of earlier runs were
 * removed when this one was prepared. */
const char kCrashEnding[] = "exited with status 125";

} // namespace

void SelfTestRows::add(const char *group, const char *check, char result, const char *detail) {
    if (count == kMax) {
        return;
    }
    Entry &e = entries[count++];
    snprintf(e.key, sizeof(e.key), "%s.%s", group, check);
    e.result = result;
    snprintf(e.detail, sizeof(e.detail), "%s", detail);
    for (char *c = e.detail; *c; ++c) {
        *c = (*c < 0x20 || *c > 0x7e || *c == '|') ? ' ' : *c;
    }
}

void selfTestManagerChecks(nbt_fs *fs, const SelfTestPrepared &prepared, SelfTestRows &r) {
    char text[64];
    r.add("manager", "release", prepared.version[0] ? 'p' : 'f',
          prepared.version[0] ? prepared.version : prepared.reason);
    const char *runner = process::runnerPath();
    const bool runs = runner && !access(runner, X_OK);
    r.add("manager", "runner", runs ? 'p' : 'f', runs ? "present" : "missing");
#if NBT_WAL_DISPLAY
    // The original NBT's car screen (nbt/display/wal.hpp): in use, turned off by the owner, or
    // failed in this version, and why.
    if (display::walScreen()) {
        const display::Gate gate = display::readGate(fs);
        snprintf(text, sizeof(text), "failed: %.48s", gate.reason); // the row keeps 40
        r.add("manager", "screen",
              gate.state == display::kGateFailed ? 'f'
              : gate.state == display::kGateOn   ? 'p'
                                                 : 's',
              gate.state == display::kGateOff      ? "turned off"
              : gate.state == display::kGateTrying ? "being opened"
              : gate.state == display::kGateFailed ? text
                                                   : "car screen in use");
    }
#endif
    storage::FilesRoot files;
    const core::Result<uint64_t> disk =
        files.open(storage::FilesRoot::location()).ok()
            ? files.freeBytes()
            : core::Result<uint64_t>::failure(core::Status::error(EIO, "no root"));
    if (disk.get()) {
        snprintf(text, sizeof(text), "%llu MB free",
                 static_cast<unsigned long long>(disk.value() / kMiB));
    }
    r.add("manager", "files", disk.get() ? 'p' : 'f', disk.get() ? text : "no hard disk");
    struct statvfs vfs;
    if (statvfs(fs->root, &vfs)) {
        r.add("manager", "space", 'f', "cannot read");
    } else {
        const uint64_t free = static_cast<uint64_t>(vfs.f_bavail) * vfs.f_frsize / kMiB;
        snprintf(text, sizeof(text), "%llu MB free", static_cast<unsigned long long>(free));
        r.add("manager", "space", free >= 32 ? 'p' : 'f', text);
    }
    // How the sound went while the applications played: the mixer's counts
    // since `prepared` (docs/audio-mixer.md). A gap in the output fails; a
    // client's queue made longer is the mixer settling on this car (car,
    // 0.5.3: two, with the tone heard whole), shown and passed.
    process::MixerState audio;
    if (!process::mixerState(&audio)) {
        r.add("manager", "audio", 's', "no mixer");
    } else {
        const unsigned gaps =
            audio.gaps >= prepared.audioGaps ? audio.gaps - prepared.audioGaps : audio.gaps;
        const unsigned grown =
            audio.grown >= prepared.audioGrown ? audio.grown - prepared.audioGrown : audio.grown;
        char route[16] = "";
        const bool routed = process::mixerRoute(route, sizeof(route));
        snprintf(text, sizeof(text), "%s%slevel %d, %u gaps, %u grown", route, routed ? ", " : "",
                 audio.level, gaps > 999 ? 999 : gaps, grown > 999 ? 999 : grown);
        r.add("manager", "audio", gaps ? 'f' : 'p', text);
    }
    // What the installer asks the launcher on Connect (`--plugin-status`,
    // docs/install-flow.md): this GUI was started by the plugin, so anything
    // but "loaded" here is a warning the installer would give wrongly.
    const char *hmiRoot = platform::unit().hmiRoot;
#ifdef NBT_TESTING
    hmiRoot = getenv("NBT_TEST_HMI_ROOT");
#endif
    const launcher::PluginStatus plugin = launcher::carPluginStatus(hmiRoot);
    const bool known = plugin != launcher::PluginStatus::NoIdrive &&
                       plugin != launcher::PluginStatus::NotInstalled;
    r.add("manager", "plugin",
          plugin == launcher::PluginStatus::Loaded ? 'p'
          : known                                  ? 'f'
                                                   : 's',
          launcher::pluginStatusToken(plugin));
    // The piece inside iDrive that keeps the controller and the media sound
    // connection from it (docs/hmi-restart.md). Car, 0.10.0: missing after a
    // wake-up, and nothing in the report said so.
    // None on a unit without it (no starter.cfg in its profile: the original NBT).
    const char *starterCfg = platform::unit().starterCfg;
#ifdef NBT_TESTING
    starterCfg = starterCfg ? getenv("NBT_TEST_STARTER_CFG") : NULL;
#endif
    const launcher::ShimStatus shim = launcher::carShimStatus(fs, starterCfg);
    r.add("manager", "shim",
          !platform::unit().starterCfg            ? 's'
          : shim == launcher::ShimStatusLoaded    ? 'p'
          : shim == launcher::ShimStatusNotLoaded ? 'f'
          : shim == launcher::ShimStatusFailed    ? 'f'
                                                  : 's',
          platform::unit().starterCfg ? launcher::shimStatusText(shim) : "not on this unit");
    // The head unit itself (docs/head-unit-builds.md): its build, the first
    // thing to know about a report from an unknown car, and whether it has
    // the Wi-Fi Direct the phone joins.
    char build[log::kFirmwareMax + 1];
    if (!log::firmwareVersion(build)) {
        r.add("unit", "firmware", 's', "build unknown");
    } else {
        r.add("unit", "firmware", log::firmwareOfThisUnit(build) ? 'p' : 'f', build);
    }
    const log::WifiParts wifi = log::wifiParts();
    r.add("unit", "wifi", wifi.wifiDirect ? 'p' : 's',
          wifi.wifiDirect ? (wifi.carplay ? "Wi-Fi Direct, CarPlay" : "Wi-Fi Direct, no CarPlay")
                          : "no Wi-Fi Direct");
}

void selfTestCrashCheck(nbt_fs *fs, const nbt_bundled_app &bundled, SelfTestRows &r) {
    log::CrashEntry entry;
    const int count = log::listCrashReports(fs, bundled.app, &entry, 1);
    const bool wanted = !strcmp(bundled.form, "guest");
    char text[SelfTestRows::kDetailMax + 1];
    if (count < 0) {
        r.add(bundled.form, "crash", 'f', "reports unreadable");
    } else if (!count) {
        if (wanted) {
            r.add(bundled.form, "crash", 'f', "no crash report");
        }
    } else if (wanted && !strcmp(entry.ending, kCrashEnding)) {
        snprintf(text, sizeof(text), "report %lu written", entry.number);
        r.add(bundled.form, "crash", 'p', text);
    } else {
        r.add(bundled.form, "crash", 'f', entry.ending); // it crashed for real (cut to fit)
    }
}

} // namespace worker
} // namespace nbt
