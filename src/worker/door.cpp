// SPDX-License-Identifier: MPL-2.0
#include "nbt/core/system.hpp"
#include "nbt/gui/phone_wake.hpp"
#include "nbt/log.h"
#include "nbt/platform/unit.hpp"
#include "nbt/storage/path_open.hpp"
#include "nbt/time_limits.h"
#include "nbt/util.h"
#include "nbt/worker/daemon.hpp"
#include "nbt/worker/phone_group.hpp"
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
namespace nbt {
namespace worker {
namespace {
volatile sig_atomic_t doorStopping = 0;
void stopDoor(int) {
    doorStopping = 1;
}
int stopped(const char *why) {
    nbt_logf("door: not started: %s", why);
    return 1;
}
} // namespace
int doorMain(const char *rootPath, int argc, char **argv) {
    const char *iface = platform::unit().phoneWifi;
    unsigned port = 8081;
    int readyFd = -1;
    for (int i = 2; i < argc; i += 2) {
        if (i + 1 == argc) {
            return 2;
        }
        uint64_t number;
        if (!strcmp(argv[i], "--ready-fd")) {
            if (nbt_parse_u64(argv[i + 1], &number, 0) || number < 3 || number >= FD_SETSIZE) {
                return 2;
            }
            readyFd = static_cast<int>(number);
        }
#ifdef NBT_TESTING
        else if (!strcmp(argv[i], "--root"))
            rootPath = argv[i + 1];
        else if (!strcmp(argv[i], "--interface")) {
            if (strcmp(argv[i + 1], "lo")) {
                return 2;
            }
            iface = "lo";
        } else if (!strcmp(argv[i], "--port")) {
            if (nbt_parse_u64(argv[i + 1], &number, 0) || !number || number > 65535) {
                return 2;
            }
            port = static_cast<unsigned>(number);
        }
#endif
        else
            return 2;
    }
    storage::ManagedRoot root;
    if (!root.initialize(rootPath).ok()) {
        return 1;
    }
    // From here every early stop says why (the launcher only sees the exit status).
    (void)nbt_log_open(root.legacy(), "door");
    char livePath[1024];
    snprintf(livePath, sizeof(livePath), "%s", gui::kDoorLivePath);
#ifdef NBT_TESTING
    if (strlen(rootPath) + 32 >= sizeof(livePath)) {
        return 1;
    }
    snprintf(livePath, sizeof(livePath), "%s/state/manager/door.live", rootPath);
#endif
    core::UniqueFd lifetime(
        storage::SafePathOpen::lockNonBlocking(root.legacy(), NBT_FS_DOOR_LOCK, "manager"));
    if (!lifetime.valid()) {
        return stopped("another door holds the lock");
    }
    process::RealChildRunner children;
    process::RealHostControl hosts;
    Worker worker(root, children, hosts);
    WebServer web(worker);
    if (!web.initialize(true).ok()) {
        return stopped("web server setup failed");
    }
    gui::PhoneWake live;
    live.state = gui::WakeOpen;
    if (nbt_fs_random_tx(live.id)) {
        return stopped("no random id");
    }
    struct sigaction action;
    memset(&action, 0, sizeof(action));
    action.sa_handler = stopDoor;
    sigemptyset(&action.sa_mask);
    if (sigaction(SIGTERM, &action, NULL) || sigaction(SIGINT, &action, NULL)) {
        return stopped("signal setup failed");
    }
    action.sa_handler = SIG_IGN;
    if (sigaction(SIGPIPE, &action, NULL)) {
        return stopped("signal setup failed");
    }
    if (readyFd >= 0) {
        if (write(readyFd, "READY\n", 6) != 6 || close(readyFd)) {
            return stopped("ready pipe closed");
        }
    }
    // From boot, for phones and phone-started applications: its own MOST
    // client, open only until the group is up (the worker has "wfd"). Under
    // Connection USB only / Off it is never registered; switching back to
    // Automatic / Wi-Fi only registers it then. An access point (the original
    // NBT) is iDrive's to switch: no MOST client, only its listener.
    WifiDirectController wfd;
    WifiDirectJob wfdJob(wfd);
    PhoneGroup group(wfdJob);
    // Group up or given up, or none on this unit: MOST client done for this session.
    bool closed = !platform::unit().phoneGroup;
    bool registered = false;
    uint64_t nextListen = 0, nextAlso = 0, nextLive = 0;
    while (!doorStopping) {
        core::Result<uint64_t> now = core::monotonicMs();
        if (!now.ok()) {
            return 1;
        }
        const bool wifi = web.wifiAllowed(now.value());
        if (!closed && wifi && !registered) {
            wfdJob.initialize("wfdboot");
            registered = true;
        }
        group.poll(now.value(), iface, !closed && wifi);
        if (!closed && (group.up() || group.gaveUp())) {
            wfdJob.shutdown(); // closes the MOST client; the group stays on
            closed = true;
            registered = false;
        } else if (!closed && !wifi && registered && !wfdJob.running()) {
            wfdJob.shutdown(); // mode now forbids Wi-Fi: drop the MOST client
            registered = false;
        }
        if (web.wifiAllowed(now.value()) && !web.listening() && now.value() >= nextListen) {
            (void)web.listen(iface, port);
            nextListen = now.value() + 1000;
        }
        // The CarPlay hotspot too, once up: a phone wireless projection keeps on it.
        const char *also = platform::unit().phoneWifiAlso;
        if (also && web.wifiAllowed(now.value()) && strcmp(iface, "lo") && !web.listeningOn(also) &&
            now.value() >= nextAlso) {
            (void)web.listenAlso(also, port);
            nextAlso = now.value() + 1000;
        }
        if (now.value() >= nextLive) {
            char checked[NBT_PATH_MAX];
            if (!root.path(NBT_FS_PHONES_DIR, "manager", NULL,
                           core::Span<char>(checked, sizeof(checked)))
                     .ok()) {
                break;
            }
            live.when = now.value();
            if (!gui::phoneWakeWrite(livePath, live)) {
                return 1;
            }
            nextLive = now.value() + NBT_DOOR_BEAT_MS;
        }
        fd_set readers, writers;
        FD_ZERO(&readers);
        FD_ZERO(&writers);
        int highest = -1;
        web.sets(&readers, &writers, &highest);
        struct timeval timeout = {0, 200000};
        const int selected = select(highest + 1, &readers, &writers, NULL, &timeout);
        if (selected < 0 && errno == EINTR) {
            continue;
        }
        if (selected < 0) {
            return 1;
        }
        now = core::monotonicMs();
        if (!now.ok()) {
            return 1;
        }
        web.handle(worker, &readers, &writers, now.value());
    }
    web.close(worker);
    return 0;
}
} // namespace worker
} // namespace nbt
