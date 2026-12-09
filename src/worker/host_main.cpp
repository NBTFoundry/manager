// SPDX-License-Identifier: MPL-2.0
#include "nbt/worker/daemon.hpp"

#include "nbt/app_compat.h"
#include "nbt/app_host.h"
#include "nbt/autostart.h"
#include "nbt/bridge.h"
#include "nbt/core/system.hpp"
#include "nbt/crypto/threads.hpp"
#include "nbt/firewall.h"
#include "nbt/fs.h"
#include "nbt/gui/phone_wake.hpp"
#include "nbt/log.h"
#include "nbt/log/head_unit.hpp"
#include "nbt/manager_store.h"
#include "nbt/process/runner_path.hpp"
#include "nbt/process/sandbox_limits.hpp"
#include "nbt/process/spawn.hpp"
#include "nbt/transaction.h"
#include "nbt/worker/shortcut_dispatch.hpp"
#include "nbt/worker/storage_report.hpp"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/select.h>
#include <unistd.h>

namespace nbt {
namespace worker {
int hostMain(const char *root, int argc, char **argv) {
    storage::ManagedRoot rootObject;
#ifdef NBT_TESTING
    const char *testRoot = NULL; // its hosts get the same --root
#endif
    if (argc < 3) {
        return 2;
    }
    // Then options in pairs: "--started-fd 3" from a start that waits for
    // the lock (spawn::detachStarted), "--root <folder>" in the tests.
    for (int i = 3; i < argc; i += 2) {
        if (i + 1 < argc && !strcmp(argv[i], "--started-fd") && !strcmp(argv[i + 1], "3")) {
            process::spawn::setStarted(process::spawn::kStartedFd);
#ifdef NBT_TESTING
        } else if (i + 1 < argc && !strcmp(argv[i], "--root")) {
            root = testRoot = argv[i + 1];
#endif
        } else {
            return 2;
        }
    }
    if (!rootObject.initialize(root).ok()) {
        return 1;
    }
    (void)nbt_log_open(rootObject.legacy(), "host");
    process::setAppExecWrapper(argv[0]); // the car's limits wrapper is this binary
    process::setRunnerBeside(argv[0]);   // and nbt-runner is beside it
#ifdef __QNX__
    if (!process::appExecWrapper()) {
        nbt_logf("host %s: no absolute path to itself; the application starts without limits",
                 argv[2]);
    }
#endif
    // An application host starts its service's host (docs/service-bridge.md).
#ifdef NBT_TESTING
    (void)nbt_app_host_set_self(argv[0], testRoot);
#else
    (void)nbt_app_host_set_self(argv[0], NULL);
#endif
    const bool service = !strncmp(argv[1], "--service", 9);
    const int automatic = !strcmp(argv[1], "--host-auto") || !strcmp(argv[1], "--service-auto");
    const int result = service ? nbt_app_service_run(rootObject.legacy(), argv[2], automatic)
                               : nbt_app_host_run_mode(rootObject.legacy(), argv[2], automatic);
    nbt_log_close();
    return result;
}

int autostartMain(const char *root, const char *self, int argc, char **argv) {
    (void)argv;
#ifdef NBT_TESTING
    if (argc == 4 && !strcmp(argv[2], "--root")) {
        root = argv[3];
    } else if (argc != 2) {
        return 2;
    }
#else
    if (argc != 2) {
        return 2;
    }
#endif
    storage::ManagedRoot rootObject;
    if (!rootObject.initialize(root).ok()) {
        return 1;
    }
#ifdef NBT_TESTING
    if (nbt_app_host_set_self(self, root)) {
        return 1;
    }
#else
    if (nbt_app_host_set_self(self, NULL)) {
        return 1;
    }
#endif
    (void)nbt_log_open(rootObject.legacy(), "autostart");
    const int result = autostartDispatch(rootObject.legacy());
    nbt_log_close();
    return result;
}

namespace {

// With the car, an application with a service starts only its service (docs/service-bridge.md).
bool declaresService(nbt_fs *fs, const char *app) {
    nbt_installed record;
    return !nbt_tx_installed(fs, app, &record) &&
           (nbt_bridge_cap_has(record.bridge.uses, "service") ||
            nbt_bridge_cap_has(record.bridge.optional, "service"));
}

} // namespace

int autostartDispatch(nbt_fs *fs) {
    char names[NBT_APP_LIST_MAX][NBT_APP_NAME_MAX + 1];
    const int count = nbt_fs_list_apps(fs, names);
    int result = count < 0 ? 1 : 0;
    for (int i = 0; i < count; ++i) {
        nbt_autostart state;
        if (nbt_autostart_load(fs, names[i], &state)) {
            result = 1;
            continue;
        }
        char reason[128];
        if (state.enabled && state.failures < NBT_AUTOSTART_FAILURE_LIMIT &&
            nbt_app_compatible(fs, names[i], reason, sizeof(reason)) == 1) {
            // Disabled until updated: not a failed start, so autostart is not paused.
            nbt_logf("autostart %s: skipped, needs an update: %s", names[i], reason);
        } else if (state.enabled && state.failures < NBT_AUTOSTART_FAILURE_LIMIT &&
                   declaresService(fs, names[i])) {
            if (nbt_app_service_start(fs, names[i], 1)) {
                result = 1;
            } else {
                nbt_logf("autostart %s: its service started", names[i]);
            }
        } else if (state.enabled && state.failures < NBT_AUTOSTART_FAILURE_LIMIT) {
            const pid_t running = nbt_app_host_pid(fs, names[i]);
            if (running < 0 || (!running && nbt_app_host_autostart(fs, names[i]))) {
                result = 1;
            } else if (!running) {
                nbt_logf("autostart %s: started", names[i]);
            }
        }
    }
    return result;
}

} // namespace worker
} // namespace nbt
