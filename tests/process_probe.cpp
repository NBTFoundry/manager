// SPDX-License-Identifier: MPL-2.0
#include "nbt/fs.h"
#include "nbt/process.h"
#include "nbt/storage/managed_root.hpp"
#include "nbt/worker/install_check_log.hpp"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

/* An install health check's run of a candidate that writes and then dies, as
 * the worker runs it: its output and how it ended reach the application log. */
static int installCheck(const char *rootPath, const char *app) {
    nbt::storage::ManagedRoot root;
    nbt::worker::InstallCheckLog log;
    char *const environment[] = {NULL};
    struct timespec delay = {0, 100000000};
    if (!root.initialize(rootPath).ok()) {
        return 2;
    }
    const int output = log.begin(const_cast<nbt_fs *>(root.legacy()), app);
    nbt::core::Result<nbt::process::ChildProcess> child =
        nbt::process::ChildProcess::start(root, app, environment, -1, -1, output, 0);
    if (output < 0 || !child.get()) {
        return 1;
    }
    log.started("v2", 2, child.value());
    nbt::core::Result<bool> running = nbt::core::Result<bool>::success(true);
    for (unsigned i = 1; i < 50 && running.get() && running.value(); ++i) {
        nanosleep(&delay, NULL);
        log.drain();
        running = child.value().poll(static_cast<uint64_t>(i) * 100);
    }
    if (child.value().running()) {
        return 1;
    }
    log.failed(child.value(), false);
    log.end();
    return 0;
}

/* The child's limit from `from`, looked at every second: running up to
 * `limitMs`, lost with `fault` 1 ms later. */
static bool lostAfter(nbt_process *child, uint64_t from, unsigned limitMs, int fault) {
    for (unsigned ms = 1000; ms <= limitMs; ms += 1000) {
        if (nbt_process_poll(child, from + ms) != 1 || child->away_ms) {
            fprintf(stderr, "lost %u ms after %llu, fault %d, away %llu\n", ms,
                    (unsigned long long)from, child->fault, (unsigned long long)child->away_ms);
            return false;
        }
    }
    const int result = nbt_process_poll(child, from + limitMs + 1);
    if (result != -1 || child->fault != fault) {
        fprintf(stderr, "after the limit: result %d fault %d\n", result, child->fault);
        return false;
    }
    return true;
}

/* The caller was held up for 20 s: the child is not lost for it, and that is said once. */
static bool excused(nbt_process *child, uint64_t last) {
    const int result = nbt_process_poll(child, last + 20000);
    if (result != 1 || child->away_ms != 20000) {
        fprintf(stderr, "after an absence: result %d fault %d away %llu\n", result, child->fault,
                (unsigned long long)child->away_ms);
        return false;
    }
    return true;
}

int main(int argc, char **argv) {
    nbt_fs fs;
    nbt_process child;
    struct timespec delay = {0, 100000000};
    char error[128];
    unsigned i;
    const char *mode = argc == 4 ? argv[3] : "stop";
    if ((argc != 3 && argc != 4) || nbt_fs_init(&fs, argv[1], error, sizeof(error))) {
        return 2;
    }
    if (!strcmp(mode, "check")) {
        return installCheck(argv[1], argv[2]);
    }
    memset(&child, 0, sizeof(child));
    child.ready_fd = child.lease_fd = -1;
    int gamepad[2] = {-1, -1};
    char fdEnv[] = "NBT_GAMEPAD_FD=7", launch[] = "NBT_LAUNCH=user",
         caps[] = "NBT_BRIDGE_CAPS=gamepad";
    char *environment[] = {fdEnv, launch, caps, NULL};
    const bool withGamepad = !strcmp(mode, "gamepad");
    if (withGamepad && socketpair(AF_UNIX, SOCK_DGRAM, 0, gamepad)) {
        return 1;
    }
    const nbt_app_channels channels = {-1, -1, gamepad[1], -1, -1, -1, -1, -1, -1,
                                       -1, -1, -1,         -1, -1, -1, -1, -1, 0};
    if (withGamepad
            ? nbt_process_start_host_channels(&fs, argv[2], environment, &channels, &child, 0)
            : nbt_process_start(&fs, argv[2], &child, 0)) {
        perror("start");
        return 1;
    }
    if (!strcmp(mode, "away-start")) {
        /* Never ready: of its 15 s it had used 2 when nobody looked for 20. */
        const bool right =
            nbt_process_poll(&child, 1000) == 1 && nbt_process_poll(&child, 2000) == 1 &&
            excused(&child, 2000) &&
            lostAfter(&child, 22000, NBT_PROCESS_READY_MS - 2000, NBT_PROCESS_FAULT_NOT_READY);
        return nbt_process_stop(&child) || !right;
    }
    for (i = 0; i < 40; ++i) {
        int result = nbt_process_poll(&child, (uint64_t)i * 100);
        if (result != 1) {
            nbt_process_stop(&child);
            return 1;
        }
        if (child.ready) {
            break;
        }
        nanosleep(&delay, NULL);
    }
    if (!child.ready) {
        return 1;
    }
    {
        int lease = nbt_fs_lease_exclusive(&fs, argv[2]);
        if (lease >= 0) {
            close(lease);
            nbt_process_stop(&child);
            return 1;
        }
    }
    if (withGamepad) {
        char data[7];
        if (recv(gamepad[0], data, sizeof(data), MSG_DONTWAIT) != 7 || memcmp(data, "gamepad", 7)) {
            return 1;
        }
        close(gamepad[0]);
        close(gamepad[1]);
    }
    if (!strcmp(mode, "away")) {
        /* Ready, then silent: 3 s from the absence's end, no longer. */
        const uint64_t last = child.looked_ms;
        const bool right = excused(&child, last) &&
                           lostAfter(&child, last + 20000, 3000, NBT_PROCESS_FAULT_HEARTBEAT);
        return nbt_process_stop(&child) || !right;
    }
    if (!strcmp(mode, "slow-exit") || !strcmp(mode, "hung") || !strcmp(mode, "away-hung")) {
        /* The child closes its ready pipe and lease, then takes 1 s to exit
         * (slow-exit) or never exits (hung): still running, not lost, until
         * NBT_PROCESS_EXIT_GRACE_MS after the close; away-hung: after the
         * absence that followed it. */
        const bool away = !strcmp(mode, "away-hung");
        const bool hung = away || !strcmp(mode, "hung");
        const uint64_t base = child.last_heartbeat_ms; // its clock stands until the close
        int result = 1;
        for (i = 0; i < 30 && result == 1 && !child.closed; ++i) {
            nanosleep(&delay, NULL);
            result = nbt_process_poll(&child, base);
        }
        if (result != 1 || !child.closed || child.closed_ms != base) {
            fprintf(stderr, "close: result %d closed %d at %llu (base %llu) fault %d\n", result,
                    child.closed, (unsigned long long)child.closed_ms, (unsigned long long)base,
                    child.fault);
            nbt_process_stop(&child);
            return 1;
        }
        if (hung) {
            const bool right = (!away || excused(&child, base)) &&
                               lostAfter(&child, away ? base + 20000 : base,
                                         NBT_PROCESS_EXIT_GRACE_MS, NBT_PROCESS_FAULT_RELEASED);
            return nbt_process_stop(&child) || !right;
        }
        for (i = 1; i < 30 && result == 1; ++i) {
            nanosleep(&delay, NULL);
            result = nbt_process_poll(&child, base + (uint64_t)i * 250);
        }
        if (result != 0 || child.exit_status != 0 || child.exit_signal || child.fault) {
            fprintf(stderr, "exit: result %d status %d signal %d fault %d\n", result,
                    child.exit_status, child.exit_signal, child.fault);
            return 1;
        }
        return 0;
    }
    if (!strcmp(mode, "stop") || withGamepad) {
        if (nbt_process_stop(&child)) {
            return 1;
        }
    } else {
        /* Non-blocking termination. A stubborn child ignores SIGTERM and must
         * still be running until the grace period expires. */
        int stubborn = !strcmp(mode, "stubborn");
        uint64_t base = 10000;
        int result = 1;
        if (strcmp(mode, "terminate") && !stubborn) {
            return 2;
        }
        if (nbt_process_reap(&child, base) != -1) {
            return 1; /* termination not requested */
        }
        if (nbt_process_terminate(&child, base) || !child.stopping ||
            nbt_process_terminate(&child, base + 1)) {
            return 1;
        }
        for (i = 0; i < 20 && result == 1; ++i) {
            nanosleep(&delay, NULL);
            result = nbt_process_reap(&child, base + 100);
        }
        if (stubborn) {
            if (result != 1 || child.killed || child.pid <= 0) {
                fprintf(stderr, "stubborn exited\n");
                return 1;
            }
            result = nbt_process_reap(&child, base + NBT_PROCESS_STOP_GRACE_MS);
            if (result < 0 || (result == 1 && !child.killed)) {
                return 1;
            }
            for (i = 0; i < 50 && result == 1; ++i) {
                nanosleep(&delay, NULL);
                result = nbt_process_reap(&child, base + NBT_PROCESS_STOP_GRACE_MS + 1);
            }
        }
        if (result != 0 || child.pid != 0 || child.stopping || child.ready_fd != -1 ||
            child.lease_fd != -1 || nbt_process_reap(&child, base) != 0) {
            return 1;
        }
    }
    {
        int lease = nbt_fs_lease_exclusive(&fs, argv[2]);
        if (lease < 0) {
            return 1;
        }
        close(lease);
    }
    return 0;
}
