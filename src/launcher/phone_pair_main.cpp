// SPDX-License-Identifier: MPL-2.0
/* The launcher's --pair-phone and --pair-phone-answer (phone_pair.hpp): the manager's
 * worker as --open starts it (the operation lock, the verified slot, its private
 * channel), without the GUI, and the pairing session on it. */
#include "nbt/fs.h"
#include "nbt/gui/phone_wake.hpp"
#include "nbt/launcher/manager_worker.hpp"
#include "nbt/launcher/phone_pair.hpp"
#include "nbt/launcher/slot_select.hpp"
#include "nbt/launcher/slot_store.hpp"
#include "nbt/log.h"
#include "nbt/platform/unit.hpp"
#include "nbt/storage/managed_root.hpp"
#include "nbt/util.h"

#include <errno.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

namespace nbt {
namespace launcher {
namespace {

const unsigned kPort = 8080; // the worker's phone port, as the GUI's SESSION
const unsigned kDefaultTimeoutS = 120;
const unsigned kMaxTimeoutS = 600;

volatile int stopped = 0;

void onStop(int) {
    stopped = 1;
}

/* SIGTERM, SIGINT, SIGHUP end the session (without SA_RESTART: a wait ends at once); a
 * closed SSH session's SIGPIPE is a write error instead. */
bool catchStops() {
    struct sigaction stop, ignore;
    memset(&stop, 0, sizeof(stop));
    memset(&ignore, 0, sizeof(ignore));
    stop.sa_handler = onStop;
    ignore.sa_handler = SIG_IGN;
    return !sigemptyset(&stop.sa_mask) && !sigemptyset(&ignore.sa_mask) &&
           !sigaction(SIGTERM, &stop, NULL) && !sigaction(SIGINT, &stop, NULL) &&
           !sigaction(SIGHUP, &stop, NULL) && !sigaction(SIGPIPE, &ignore, NULL);
}

/* "usb|wifi [--timeout S]" */
bool parse(int argc, char **argv, PairOptions *o) {
    if ((argc != 1 && argc != 3) || (strcmp(argv[0], "usb") && strcmp(argv[0], "wifi"))) {
        return false;
    }
    o->usb = !strcmp(argv[0], "usb");
    o->timeoutS = kDefaultTimeoutS;
    o->iface = platform::unit().phoneWifi;
    o->port = kPort;
    uint64_t seconds = 0;
    if (argc == 3 && (strcmp(argv[1], "--timeout") || nbt_parse_u64(argv[2], &seconds, 0) ||
                      !seconds || seconds > kMaxTimeoutS)) {
        return false;
    }
    if (seconds) {
        o->timeoutS = static_cast<unsigned>(seconds);
    }
#ifdef NBT_TESTING
    const char *iface = getenv("NBT_TEST_PAIR_IFACE");
    if (iface && *iface) {
        o->iface = iface;
        o->port = 0;
    }
#endif
    return true;
}

int usage(FILE *out) {
    fprintf(out, "RESULT USAGE\n");
    return kPairUsage;
}

int busy(FILE *out, int code) {
    const bool held = code == EAGAIN || code == EACCES || code == EBUSY || code == EWOULDBLOCK;
    fprintf(out, held ? "RESULT BUSY the manager is in use\n"
                      : "RESULT FAILED the manager could not start\n");
    return held ? kPairBusy : kPairNotPaired;
}

/* The worker on `client`; the session; QUIT. */
int pair(gui::WorkerClient &client, const PairOptions &o, FILE *out) {
    nbt_logf("pairing a phone from the installer (%s)", o.usb ? "usb" : "wifi");
    const int code = pairPhoneSession(client, o, &stopped, out);
    nbt_logf("pairing from the installer ended (status %d)", code);
    char reply[16];
    (void)client.request("QUIT", core::Span<char>(reply, sizeof(reply)), 5000);
    client.close();
    return code;
}

} // namespace

int pairPhoneMain(int argc, char **argv, FILE *out) {
    setvbuf(out, NULL, _IOLBF, 0);
    PairOptions options;
    if (!parse(argc, argv, &options)) {
        return usage(out);
    }
    if (!catchStops() || nbt_child_reaping_init()) {
        fprintf(out, "RESULT FAILED the manager could not start\n");
        return kPairNotPaired;
    }
    fprintf(out, "PAIR_PHONE 1 method=%s timeout=%u\n", options.usb ? "usb" : "wifi",
            options.timeoutS);
    const char *path = "/var/opt/nbt-manager";
#ifdef NBT_TESTING
    path = getenv("NBT_TEST_MANAGER_ROOT");
    const char *test = getenv("NBT_TEST_PAIR_WORKER");
    if (path && test) { // the host worker on a test root, without slots
        gui::WorkerClient client;
        if (!client.spawnTest(test, path).ok()) {
            return busy(out, 0);
        }
        return pair(client, options, out);
    }
#endif
    nbt_fs fs;
    char error[160];
    if (!path || nbt_fs_init(&fs, path, error, sizeof(error))) {
        return busy(out, 0);
    }
    (void)nbt_log_open(&fs, "launcher");
    storage::ManagedRoot root(fs);
    core::Result<core::UniqueFd> operation = root.managerOperationLock();
    if (!operation.ok()) {
        return busy(out, operation.status().code());
    }
    SlotStore store(root);
    nbt_manager_state state;
    bool trial = false;
    ManagerWorker worker;
    if (!selectSlot(root, store, state, trial).ok()) {
        return busy(out, 0);
    }
    core::Result<core::UniqueFd> channel = worker.start(root, state.active.slot);
    gui::WorkerClient client;
    if (!channel.ok() || !client.attach(channel.value().release()).ok()) {
        return busy(out, 0);
    }
    const int code = pair(client, options, out);
    worker.stop();
    return code;
}

int pairPhoneAnswer(int argc, char **argv, FILE *out) {
    const size_t length = argc == 2 ? strlen(argv[0]) : 0;
    bool hex = length >= 1 && length <= 32;
    for (size_t i = 0; hex && i < length; ++i) {
        hex = (argv[0][i] >= '0' && argv[0][i] <= '9') || (argv[0][i] >= 'a' && argv[0][i] <= 'f');
    }
    if (!hex || (strcmp(argv[1], "yes") && strcmp(argv[1], "no"))) {
        return usage(out);
    }
    char text[48];
    const int n = snprintf(text, sizeof(text), "%s %s\n", argv[0], argv[1]);
    const int fd = gui::privateRecordOpen(pairAnswerPath(), true);
    bool ok = fd >= 0 && !ftruncate(fd, 0) && write(fd, text, static_cast<size_t>(n)) == n;
    const int code = ok ? 0 : errno;
    ok = fd >= 0 && !close(fd) && ok;
    if (!ok) {
        fprintf(out, "RESULT FAILED %s\n", strerror(code ? code : EIO));
        return kPairNotPaired;
    }
    fprintf(out, "ANSWERED\n");
    return 0;
}

} // namespace launcher
} // namespace nbt
