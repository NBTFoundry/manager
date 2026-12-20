// SPDX-License-Identifier: MPL-2.0
/* The installed manager's worker, as the launcher's --open starts it, without
 * the GUI (the QNX 6.5 VM has no Screen): the manager operation lock, the
 * active slot verified (selectSlot), the slot's worker spawned with its
 * private channel (ManagerWorker), then the GUI's client on the other end
 * (WorkerClient: HELLO, STATUS, LIST, QUIT) and the worker's own exit.
 * tests/vm_manager_unit.sh runs it after the bootstrap (make vm-manager-test).
 * Usage: vm-manager-probe [<manager root>]; prints "vm-manager-probe: PASS". */
#include "nbt/fs.h"
#include "nbt/gui/worker_client.hpp"
#include "nbt/launcher/manager_worker.hpp"
#include "nbt/launcher/slot_select.hpp"
#include "nbt/launcher/slot_store.hpp"
#include "nbt/storage/managed_root.hpp"
#include "nbt/util.h"

#include <stdio.h>
#include <string.h>

namespace {

int fail(const char *step, const nbt::core::Status &status) {
    printf("vm-manager-probe: FAIL %s: %s (%s)\n", step, status.message(), strerror(status.code()));
    return 1;
}

/* One request; the reply printed with its tabs as spaces. */
bool ask(nbt::gui::WorkerClient &client, const char *command, char *reply, size_t size) {
    const nbt::core::Status status =
        client.request(command, nbt::core::Span<char>(reply, size), 5000);
    if (!status.ok()) {
        fail(command, status);
        return false;
    }
    char shown[256];
    snprintf(shown, sizeof(shown), "%s", reply);
    for (char *c = shown; *c; ++c) {
        *c = *c == '\t' ? ' ' : *c;
    }
    printf("vm-manager-probe: %s -> %s\n", command, shown);
    return true;
}

} // namespace

int main(int argc, char **argv) {
    const char *path = argc > 1 ? argv[1] : "/var/opt/nbt-manager";
    nbt_fs fs;
    char error[160];
    if (argc > 2 || nbt_child_reaping_init() || nbt_fs_init(&fs, path, error, sizeof(error))) {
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
        if (!ask(client, "STATUS", reply, sizeof(reply)) || strncmp(reply, "STATUS\t", 7) ||
            !ask(client, "LIST", reply, sizeof(reply)) || strncmp(reply, "APPS\t", 5) ||
            !ask(client, "QUIT", reply, sizeof(reply)) || strcmp(reply, "OK")) {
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
