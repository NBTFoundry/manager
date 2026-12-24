// SPDX-License-Identifier: MPL-2.0
#include "nbt/app_provision.h"
#include "nbt/display/kd_probe.hpp"
#include "nbt/display/screen_check.hpp"
#include "nbt/fs.h"
#include "nbt/launcher/capture_selftest.hpp"
#include "nbt/launcher/display_gate.hpp"
#include "nbt/launcher/door.hpp"
#include "nbt/launcher/hmi_restart.hpp"
#include "nbt/launcher/phone_pair.hpp"
#include "nbt/launcher/plugin_status.hpp"
#include "nbt/launcher/shim_trial.hpp"
#include "nbt/log.h"
#include "nbt/manager_bootstrap.h"
#include "nbt/manager_receive.h"
#include "nbt/manager_refresh.h"
#include "nbt/manager_supervisor.h"
#include "nbt/platform/build.hpp"
#include "nbt/platform/unit.hpp"
#include "nbt/storage/capture_install.hpp"
#include "nbt/util.h"
#include "nbt/worker/shortcut_dispatch.hpp"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

namespace {

/* iDrive's plugin folder and starter.cfg (NULL where the unit has no capture
 * shim); 1 when a test left them unset. */
int capturePaths(const char **hmi, const char **starterCfg) {
    *hmi = nbt::platform::unit().hmiRoot;
    *starterCfg = nbt::platform::unit().starterCfg;
#ifdef NBT_TESTING
    *hmi = getenv("NBT_TEST_HMI_ROOT");
    *starterCfg = getenv("NBT_TEST_STARTER_CFG");
    if (!*hmi) {
        return 1;
    }
#endif
    return 0;
}

} // namespace

int main(int argc, char **argv) {
    const char *root = "/var/opt/nbt-manager";
#ifdef NBT_TESTING
    if (!nbt::platform::selectUnitFromEnvironment()) {
        return 2;
    }
#endif
    nbt_fs fs;
    char error[160];
    int bootstrap = argc == 6 && !strcmp(argv[1], "--bootstrap-manager");
    uint64_t key_size = 0;
    int transfer =
        argc == 4 && (!strcmp(argv[1], "--stage-update") || !strcmp(argv[1], "--stage-recovery"));
    uint64_t size = 0;
    unsigned char digest[32];
    int provision = argc == 7 && !strcmp(argv[1], "--provision-app");
    int refresh = argc == 2 && !strcmp(argv[1], "--refresh-setup");
    int removeCapture = argc == 2 && !strcmp(argv[1], "--remove-capture");
    int capabilities = argc == 2 && !strcmp(argv[1], "--capabilities");
    /* The capture shim, kept automatically (docs/hmi-restart.md): --shim-check
     * (the plugin, 60 s after iDrive started; --door, --autostart and --open
     * make the same check first), --shim on|off, --try-shim. */
    int tryShim = argc == 2 && !strcmp(argv[1], "--try-shim");
    int shimCheck = argc == 2 && !strcmp(argv[1], "--shim-check");
    int shimSwitch = argc == 3 && !strcmp(argv[1], "--shim") &&
                     (!strcmp(argv[2], "on") || !strcmp(argv[2], "off"));
    if (capabilities) {
        printf("formats=NBTRLS1,NBTRLS2,NBTRLS3,NBTRLS4\n");
        return 0;
    }
    /* --restart-hmi: iDrive's program alone, through the process manager
     * (docs/hmi-restart.md); the installer's experimental test tool. */
    if (argc == 2 && !strcmp(argv[1], "--restart-hmi")) {
        return nbt::launcher::restartHmi(stdout);
    }
    /* --plugin-status: whether iDrive loaded the plugin, read-only, no lock.
     * The installer runs it after a Connect to warn when a head unit is not
     * coded for apps (docs/install-flow.md). */
    if (argc == 2 && !strcmp(argv[1], "--plugin-status")) {
        const char *hmi = NULL, *starterCfg = NULL;
        if (capturePaths(&hmi, &starterCfg)) {
            return 1;
        }
        return nbt::launcher::pluginStatusReport(hmi, stdout);
    }
#if NBT_WAL_CODE
    /* --display-probe [options]: the original NBT's display stack, read-only unless asked
     * (src/display/kd_probe.cpp, docs/original-nbt.md); the installer's Display test runs it.
     * Not in NBT Evo's launcher, which answers 2 as for any unknown verb. */
    if (argc >= 2 && !strcmp(argv[1], "--display-probe")) {
        return nbt::display::displayProbeMain(argc - 2, argv + 2, stdout);
    }
    /* --screen-check: whether a camera or a video is on the screen, for the plugin's
     * open from the phone (src/display/wal_check.cpp). */
    if (argc == 2 && !strcmp(argv[1], "--screen-check")) {
        return nbt::display::screenCheckMain(stdout);
    }
    /* --display-status|--display-enable|--display-disable|--display-retry: whether the GUI
     * uses the car screen, the installer's switch (src/launcher/display_gate.cpp). */
    if (argc == 2 && nbt::launcher::isDisplayVerb(argv[1])) {
        return nbt::launcher::displayVerb(argv[1], root, stdout);
    }
#endif
#if !NBT_EVO_ONLY
    /* --pair-phone usb|wifi [--timeout S], --pair-phone-answer <id> yes|no: pairing a phone
     * with the installer showing what the car's screen would (src/launcher/phone_pair.cpp). */
    if (argc >= 2 && !strcmp(argv[1], "--pair-phone")) {
        return nbt::launcher::pairPhoneMain(argc - 2, argv + 2, stdout);
    }
    if (argc >= 2 && !strcmp(argv[1], "--pair-phone-answer")) {
        return nbt::launcher::pairPhoneAnswer(argc - 2, argv + 2, stdout);
    }
#endif
    /* --capture-selftest <shim> <dir>: the install's live test of the capture
     * shim (src/launcher/capture_selftest.cpp), run in a child process. */
    if (argc == 4 && !strcmp(argv[1], "--capture-selftest")) {
        char detail[160];
        bool observer = false;
        if (nbt::launcher::captureSelfTest(argv[2], argv[3], detail, sizeof(detail), &observer)) {
            printf("CAPTURE_SELFTEST FAILED %s\n", detail); // read by the install
            return 1;
        }
        printf("CAPTURE_SELFTEST OK %s\n", observer ? "observer" : "active");
        return 0;
    }
    if (nbt_child_reaping_init()) {
        return 1;
    }
    const int autostart = argc == 2 && !strcmp(argv[1], "--autostart");
    const unsigned shortcut = argc == 2 ? nbt::worker::shortcutSlot(argv[1]) : 0;
    const bool returnApp = argc == 2 && !strcmp(argv[1], "--return-app");
    const bool stopAll = argc == 2 && !strcmp(argv[1], "--stop-all");
    if (!(argc == 2 && !strcmp(argv[1], "--open")) && !(argc == 2 && !strcmp(argv[1], "--door")) &&
        !autostart && !shortcut && !returnApp && !stopAll && !transfer && !bootstrap &&
        !provision && !refresh && !removeCapture && !tryShim && !shimCheck && !shimSwitch) {
        return 2;
    }
    /* --provision-app <app> <compat> <key-size> <package-size> <package-sha256> */
    if (provision &&
        (nbt_parse_u64(argv[4], &key_size, 0) || !key_size || nbt_parse_u64(argv[5], &size, 0) ||
         !size || nbt_hex_decode(argv[6], digest, sizeof(digest)))) {
        return 2;
    }
    if (transfer && (nbt_parse_u64(argv[2], &size, 0) || !size ||
                     nbt_hex_decode(argv[3], digest, sizeof(digest)))) {
        return 2;
    }
    if (bootstrap &&
        (nbt_parse_u64(argv[2], &key_size, 0) || !key_size || nbt_parse_u64(argv[3], &size, 0) ||
         !size || nbt_hex_decode(argv[5], digest, sizeof(digest)))) {
        return 2;
    }
#ifdef NBT_TESTING
    root = getenv("NBT_TEST_MANAGER_ROOT");
    if (!root) {
        return 1;
    }
#endif
    if (bootstrap) {
        if (nbt_manager_bootstrap(root, 0, key_size, size, argv[4], digest, error, sizeof(error))) {
            fprintf(stderr, "%s\n", error);
            return 1;
        }
        printf("INSTALLED\n");
        return 0;
    }
    if (provision) {
        if (nbt_app_provision(root, 0, argv[2], argv[3], key_size, size, digest, error,
                              sizeof(error))) {
            fprintf(stderr, "%s\n", error);
            return 1;
        }
        printf("PROVISIONED\n");
        return 0;
    }
    if (nbt_fs_init(&fs, root, error, sizeof(error))) {
        fprintf(stderr, "nbt-manager-launcher: %s\n", error);
        return 1;
    }
    if (stopAll) {
        return nbt::launcher::stopAll(&fs, stdout);
    }
    if (tryShim || shimCheck || shimSwitch) {
        const char *hmi = NULL, *starterCfg = NULL;
        if (capturePaths(&hmi, &starterCfg) || !starterCfg) {
            return 1;
        }
        (void)nbt_log_open(&fs, "launcher");
        if (shimCheck) { // no operation lock: an open manager must not cost a strike
            return nbt::launcher::shimCheck(&fs, starterCfg, stdout);
        }
        const int lock = nbt_fs_manager_operation_lock(&fs);
        if (lock < 0) {
            fprintf(stderr, "cannot lock manager operations\n");
            return 1;
        }
        const int rc =
            tryShim ? nbt::launcher::tryShim(&fs, starterCfg, stdout)
                    : nbt::launcher::shimSwitch(&fs, starterCfg, !strcmp(argv[2], "on"), stdout);
        close(lock);
        return rc;
    }
    if (removeCapture) {
        const char *hmi = NULL, *starterCfg = NULL;
        if (capturePaths(&hmi, &starterCfg)) {
            return 1;
        }
        const int lock = nbt_fs_manager_operation_lock(&fs);
        if (lock < 0) {
            fprintf(stderr, "cannot lock manager operations\n");
            return 1;
        }
        int rc = 0;
        if (starterCfg) {
            rc = nbt_capture_remove_installed(&fs, hmi, starterCfg, NULL, error, sizeof(error));
        } else {
            const int tx = nbt_fs_exists(&fs, NBT_FS_CAPTURE_TX, "manager", NULL);
            const int orig = nbt_fs_exists(&fs, NBT_FS_CAPTURE_STARTER_ORIG, "manager", NULL);
            if (tx != 0 || orig != 0) {
                snprintf(error, sizeof(error), "capture removal requires starter.cfg path");
                rc = -1;
            }
        }
        close(lock);
        if (rc) {
            fprintf(stderr, "%s\n", error);
            return 1;
        }
        printf("CAPTURE_REMOVED\n");
        return 0;
    }
    if (refresh) { /* the installer's Update, after --stage-update (manager_refresh.h) */
        const char *hmi = NULL, *starterCfg = NULL;
        unsigned changed = 0;
        if (capturePaths(&hmi, &starterCfg)) {
            return 1;
        }
        (void)nbt_log_open(&fs, "launcher");
        if (nbt_manager_refresh_staged(&fs, hmi, &changed, error, sizeof(error))) {
            fprintf(stderr, "%s\n", error);
            return 1;
        }
        nbt_logf("installer update: launcher %s, plugin %s, capture %s",
                 changed & NBT_REFRESH_LAUNCHER ? "replaced" : "current",
                 changed & NBT_REFRESH_PLUGIN ? "replaced" : "current",
                 changed & NBT_REFRESH_CAPTURE_REFUSED ? "refused"
                 : changed & NBT_REFRESH_CAPTURE       ? "replaced"
                                                       : "current");
        if (changed & NBT_REFRESH_CAPTURE_REFUSED) {
            fprintf(stderr, "%s\n", error); // "capture shim refused, ...", read by the installer
        }
        /* "plugin": iDrive loads the replaced entry or preload only after a restart. */
        printf(changed & (NBT_REFRESH_PLUGIN | NBT_REFRESH_CAPTURE) ? "REFRESHED plugin\n"
                                                                    : "REFRESHED\n");
        return 0;
    }
    if (autostart || (argc == 2 && (!strcmp(argv[1], "--door") || !strcmp(argv[1], "--open")))) {
        // The plugin's first job in this start of the head unit: iDrive runs,
        // so the capture shim's file is written again for the next start.
        const char *hmi = NULL, *starterCfg = NULL;
        if (!capturePaths(&hmi, &starterCfg) && starterCfg) {
            (void)nbt::launcher::shimCheck(&fs, starterCfg, stdout, true);
        }
    }
    if (argc == 2 && !strcmp(argv[1], "--door")) {
        return nbt::launcher::startDoor(&fs);
    }
    if (autostart) {
        (void)nbt_log_open(&fs, "launcher");
        return nbt::launcher::runAutostart(&fs);
    }
    if (shortcut) {
        (void)nbt_log_open(&fs, "launcher");
        return nbt::launcher::runShortcut(&fs, shortcut);
    }
    if (returnApp) {
        return nbt::launcher::returnApp(&fs);
    }
    if (transfer) {
        if (nbt_manager_receive_update(&fs, 0, size, digest, !strcmp(argv[1], "--stage-recovery"),
                                       error, sizeof(error))) {
            fprintf(stderr, "%s\n", error);
            return 1;
        }
        if (*error) {
            fprintf(stderr, "%s\n", error);
        }
        printf("PENDING\n");
        return 0;
    }
    return nbt_manager_supervise(&fs) ? 1 : 0;
}
