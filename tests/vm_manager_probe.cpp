// SPDX-License-Identifier: MPL-2.0
/* The installed manager's worker, as the launcher's --open starts it, without
 * the GUI (the QNX 6.5 VM has no Screen): the manager operation lock, the
 * active slot verified (selectSlot), the slot's worker spawned with its
 * private channel (ManagerWorker), then the GUI's client on the other end
 * (WorkerClient: HELLO, STATUS, LIST, QUIT) and the worker's own exit.
 * tests/vm_manager_unit.sh runs it after the bootstrap (make vm-manager-test).
 * Usage: vm-manager-probe [<manager root> [<request>...]]; prints
 * "vm-manager-probe: PASS". The requests replace STATUS and LIST, as somebody at the
 * car's screen would make them: "@pair" says yes to the phone that asks to be paired,
 * "@approve" to the installation of what it sent,
 * "@until <text>|<request>" repeats a request until its answer holds the text,
 * "@wait <seconds>" (docs/entrynav2.md).
 * "@touch" alone: the touch samples' way to an application (touch_channel.hpp)
 * on the unit's filesystem and network stack, no worker started; and the touch
 * port shared with iDrive and the gesture camera (touch_camera.hpp). */
#include "nbt/fs.h"
#include "nbt/gui/worker_client.hpp"
#include "nbt/launcher/manager_worker.hpp"
#include "nbt/launcher/slot_select.hpp"
#include "nbt/launcher/slot_store.hpp"
#include "nbt/process/touch_channel.hpp"
#include "nbt/storage/managed_root.hpp"
#include "nbt/util.h"
#include "touch_camera.hpp"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

namespace {

int fail(const char *step, const nbt::core::Status &status) {
    printf("vm-manager-probe: FAIL %s: %s (%s)\n", step, status.message(), strerror(status.code()));
    return 1;
}

/* One request; the reply printed with its tabs as spaces. */
bool ask(nbt::gui::WorkerClient &client, const char *command, char *reply, size_t size,
         bool quiet = false) {
    const nbt::core::Status status =
        client.request(command, nbt::core::Span<char>(reply, size), 5000);
    if (!status.ok()) {
        fail(command, status);
        return false;
    }
    if (quiet) {
        return true;
    }
    char shown[256];
    snprintf(shown, sizeof(shown), "%s", reply);
    for (char *c = shown; *c; ++c) {
        *c = *c == '\t' ? ' ' : *c;
    }
    printf("vm-manager-probe: %s -> %s\n", command, shown);
    return true;
}

const unsigned kPatience = 80; // half seconds; an emulated unit is slow

bool until(nbt::gui::WorkerClient &client, const char *text, const char *command, char *reply,
           size_t size) {
    for (unsigned i = 0; i < kPatience; ++i) {
        if (!ask(client, command, reply, size, true)) {
            return false;
        }
        if (strstr(reply, text)) {
            return ask(client, command, reply, size);
        }
        usleep(500000);
    }
    printf("vm-manager-probe: FAIL %s never said %s: %s\n", command, text, reply);
    return false;
}

bool step(nbt::gui::WorkerClient &client, char *command, char *reply, size_t size) {
    if (!strncmp(command, "@wait ", 6)) {
        sleep(static_cast<unsigned>(atoi(command + 6)));
        return true;
    }
    if (!strncmp(command, "@until ", 7)) {
        char *request = strchr(command, '|');
        if (!request) {
            return false;
        }
        *request++ = 0;
        return until(client, command + 7, request, reply, size);
    }
    if (!strcmp(command, "@pair")) {
        char action[80], yes[96];
        if (!ask(client, "PHONE OPEN", reply, size) ||
            !until(client, "PHONE\tpair\t", "PHONE STATUS", reply, size) ||
            sscanf(reply, "PHONE pair %79s", action) != 1) {
            return false;
        }
        snprintf(yes, sizeof(yes), "PHONE YES %s", action);
        return ask(client, yes, reply, size) && !strcmp(reply, "OK paired");
    }
    if (!strcmp(command, "@approve")) { // the package the phone sent, by its hash
        char hash[65], approve[96];
        if (!until(client, "approve in iDrive", "STATUS", reply, size) ||
            sscanf(reply, "STATUS\t%*[^\t]\t%*[^\t]\t%*[^\t]\t%*[^\t]\t%*[^\t]\t%64s", hash) != 1) {
            return false;
        }
        snprintf(approve, sizeof(approve), "APPROVE %s normal", hash);
        return ask(client, approve, reply, size) && !strcmp(reply, "OK installing");
    }
    return ask(client, command, reply, size) && strncmp(reply, "ERR", 3);
}

/* `count` samples written at once, numbered from `first`: each must come as a
 * datagram of its own. */
bool samples(int writer, int app, uint32_t first, unsigned count) {
    uint8_t bytes[4 * nbt::touch::kMaxBytes];
    size_t used = 0;
    for (unsigned i = 0; i < count; ++i) {
        nbt::touch::Frame frame = nbt::touch::Frame();
        frame.sequence = first + i;
        frame.width = 1440;
        frame.height = 540;
        frame.count = static_cast<uint8_t>(i % 2);
        frame.contacts[0] = nbt::touch::Contact{0, nbt::touch::Down, 100, 200};
        used += nbt::touch::encode(frame, bytes + used);
    }
    if (!nbt::process::sendTouch(writer, bytes, used)) {
        return false;
    }
    for (unsigned i = 0, waited = 0; i < count && waited < 200;) {
        nbt::touch::Frame frame;
        const ssize_t got = recv(app, bytes, sizeof(bytes), MSG_DONTWAIT);
        if (got < 0) {
            usleep(10000);
            ++waited;
        } else if (!nbt::touch::decode(bytes, static_cast<size_t>(got), frame) ||
                   frame.sequence != first + i++) {
            return false;
        } else if (i == count) {
            return true;
        }
    }
    return false;
}

const char *touchFault(const char *root) {
    using nbt::process::connectTouch;
    const char *const app = "touchprobe";
    char folder[200], fifo[220];
    struct stat st;
    snprintf(folder, sizeof(folder), "%s/state/%s", root, app);
    snprintf(fifo, sizeof(fifo), "%s/touch", folder);
    signal(SIGPIPE, SIG_IGN);
    if (mkdir(folder, 0700)) {
        return "state folder";
    }
    for (unsigned round = 0; round < 3; ++round) {
        nbt::process::TouchChannel channel;
        if (connectTouch(root, app).valid()) {
            return "a writer without a host";
        }
        if (!channel.open(root, app)) {
            return "open";
        }
        nbt::core::UniqueFd received(dup(channel.fd()));
        channel.spawned(true);
        nbt::core::UniqueFd first = connectTouch(root, app);
        if (!first.valid() || !samples(first.get(), received.get(), 1, 4)) {
            return "first writer";
        }
        first.reset();
        const clock_t before = clock();
        sleep(1);
        if (clock() - before > CLOCKS_PER_SEC / 4) {
            return "busy without a writer";
        }
        nbt::core::UniqueFd second = connectTouch(root, app);
        if (!second.valid() || !samples(second.get(), received.get(), 5, 3)) {
            return "second writer";
        }
        channel.close();
        const uint8_t byte = 0;
        if (nbt::process::sendTouch(second.get(), &byte, 1) || errno != EPIPE) {
            return "a writer outlives its host";
        }
        if (!lstat(fifo, &st)) {
            return "FIFO left behind";
        }
    }
    return rmdir(folder) ? "folder" : NULL;
}

} // namespace

int main(int argc, char **argv) {
    const char *path = argc > 1 ? argv[1] : "/var/opt/nbt-manager";
    nbt_fs fs;
    char error[160];
    setvbuf(stdout, NULL, _IOLBF, 0); // the test follows what it prints
    if (argc == 3 && !strcmp(argv[2], "@touch")) {
        const char *fault = touchFault(path);
        fault = fault ? fault : touch_camera::fault();
        printf("vm-manager-probe: touch %s%s\n", fault ? "FAIL " : "ok", fault ? fault : "");
        return fault ? 1 : 0;
    }
    if (nbt_child_reaping_init() || nbt_fs_init(&fs, path, error, sizeof(error))) {
        printf("vm-manager-probe: FAIL manager root %s\n", path);
        return 1;
    }
    nbt::storage::ManagedRoot root(fs);
    nbt::core::Result<nbt::core::UniqueFd> operation = root.managerOperationLock();
    if (!operation.ok()) {
        return fail("operation lock", operation.status());
    }
    nbt::launcher::SlotStore store(root);
    nbt_manager_state state;
    bool trial = false;
    nbt::core::Status status = nbt::launcher::selectSlot(root, store, state, trial);
    if (!status.ok()) {
        return fail("slot", status);
    }
    char hash[65];
    for (unsigned i = 0; i < 32; ++i) {
        snprintf(hash + 2 * i, 3, "%02x", state.active.release_hash[i]);
    }
    printf("vm-manager-probe: slot %u verified, sequence %llu, release %s%s\n", state.active.slot,
           static_cast<unsigned long long>(state.active.sequence), hash, trial ? ", on trial" : "");
    nbt::launcher::ManagerWorker worker;
    nbt::core::Result<nbt::core::UniqueFd> channel = worker.start(root, state.active.slot);
    if (!channel.ok()) {
        return fail("worker start", channel.status());
    }
    char reply[1024];
    {
        nbt::gui::WorkerClient client;
        status = client.attach(channel.value().release());
        if (!status.ok()) {
            return fail("HELLO", status);
        }
        printf("vm-manager-probe: worker pid %d answered HELLO\n", static_cast<int>(worker.pid()));
        bool good = true;
        for (int i = 2; good && i < argc; ++i) {
            good = step(client, argv[i], reply, sizeof(reply));
        }
        if (argc <= 2) {
            good = ask(client, "STATUS", reply, sizeof(reply)) && !strncmp(reply, "STATUS\t", 7) &&
                   ask(client, "LIST", reply, sizeof(reply)) && !strncmp(reply, "APPS\t", 5);
        }
        if (!good || !ask(client, "QUIT", reply, sizeof(reply)) || strcmp(reply, "OK")) {
            printf("vm-manager-probe: FAIL unexpected answer\n");
            return 1;
        }
    } // the GUI's end closes: the worker ends
    worker.stop();
    printf("vm-manager-probe: worker %s\n", worker.exitReason());
    if (strcmp(worker.exitReason(), "exited with status 0")) {
        printf("vm-manager-probe: FAIL worker end\n");
        return 1;
    }
    printf("vm-manager-probe: PASS\n");
    return 0;
}
