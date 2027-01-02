// SPDX-License-Identifier: MPL-2.0
#include "nbt/worker/worker_tasks.hpp"

#include "nbt/app_provision.h"
#include "nbt/app_remove.h"
#include "nbt/bridge.h"
#include "nbt/core/secure.hpp"
#include "nbt/manager_refresh.h"
#include "nbt/package/package_verifier.hpp"
#include "nbt/signers.h"
#include "nbt/storage/presentation.hpp"
#include "nbt/transaction.h"
#include "nbt/util.h"
#include "nbt/worker/usb_files.hpp"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

namespace nbt {
namespace worker {
namespace {

void closeOwned(int &fd) {
    if (fd >= 0) {
        close(fd);
        fd = -1;
    }
}

// One more application than are listed would be out of reach: not listed, not uninstalled.
bool roomForNew(TaskContext &c) {
    char names[NBT_APP_LIST_MAX][NBT_APP_NAME_MAX + 1];
    if (nbt_fs_list_apps(c.fs, names) < NBT_APP_LIST_MAX) {
        return true;
    }
    snprintf(c.error, sizeof(c.error), "%d applications are installed: uninstall one first",
             NBT_APP_LIST_MAX);
    return false;
}

int verifyNew(TaskContext &c) {
    if (!roomForNew(c)) {
        return -1;
    }
    nbt_bridge_provider provider;
    nbt_bridge_current(&provider);
    if (nbt_signer_find(c.fs, c.fd, c.signer)) {
        snprintf(c.error, sizeof(c.error), "%s",
                 errno == EACCES ? "not signed by a key this car trusts"
                                 : "cannot read the signing key");
        return -1;
    }
    const core::Result<crypto::RsaPublicKey> key = package::signerKey(c.fs, c.signer);
    if (!key.ok()) {
        snprintf(c.error, sizeof(c.error), "cannot read the signing key");
        return -1;
    }
    return package::verifyPackage(c.fd, key.value(), c.app, c.compatibility, &c.pending, c.error,
                                  sizeof(c.error)) ||
                   nbt_bridge_check(&c.pending.bridge, &provider, NULL, NULL, c.error,
                                    sizeof(c.error))
               ? -1
               : 0;
}

int installNew(TaskContext &c) {
    if (!roomForNew(c)) { // a batch verified its packages before it installed any
        return -1;
    }
    // What an uninstall or a first install cut short left of it goes first.
    if (nbt_fs_app_present(c.fs, c.app) == 1 && nbt_app_remove(c.fs, c.app) != NBT_APP_REMOVED) {
        snprintf(c.error, sizeof(c.error), "an earlier copy cannot be removed");
        return -1;
    }
    if (c.fd < 0) {
        snprintf(c.error, sizeof(c.error), "upload missing");
        return -1;
    }
    return nbt_app_install_new(c.fs, c.app, c.fd, c.digest, c.signer, c.error, sizeof(c.error));
}

} // namespace

void clearTask(TaskContext &context) {
    core::secureClear(context.digest, sizeof(context.digest));
    memset(&context, 0, sizeof(context));
    context.fd = -1;
}

const char *taskName(Task task) {
    switch (task) {
    case Task::VerifyNew:
    case Task::VerifyInstalled:
        return "verification";
    case Task::RebuildManager:
        return "patched release";
    case Task::InstallNew:
    case Task::InstallUpdate:
        return "install copy";
    case Task::Setup:
        return "setup";
    case Task::FilesScan:
        return "USB scan";
    case Task::FilesImport:
        return "USB import";
    case Task::SelfTest:
        return "self test";
    default:
        return "task";
    }
}

void runTask(void *raw) {
    TaskContext &c = *static_cast<TaskContext *>(raw);
    uint64_t started = 0, ended = 0;
    (void)nbt_monotonic_ms(&started);
    c.error[0] = 0;
#ifdef NBT_TESTING
    const char *delay = getenv("NBT_TEST_TASK_DELAY_MS"); // a slow car's flash
    if (delay && delay[0]) {
        const long ms = strtol(delay, NULL, 10);
        const struct timespec pause = {static_cast<time_t>(ms / 1000), (ms % 1000) * 1000000L};
        nanosleep(&pause, NULL);
    }
#endif
    switch (c.task) {
    case Task::VerifyNew:
        c.result = verifyNew(c);
        break;
    case Task::VerifyInstalled:
        c.result = nbt_tx_verify(c.fs, c.app, &c.pending, c.error, sizeof(c.error));
        if (!c.result && nbt_app_signer(c.fs, c.app, c.signer)) {
            c.signer[0] = 0;
        }
        break;
    case Task::RebuildManager:
        c.result = rebuildManager(c.fs, c.error, sizeof(c.error));
        break;
    case Task::InstallNew:
        c.result = installNew(c);
        break;
    case Task::InstallUpdate:
        c.result = nbt_tx_begin(c.fs, c.app, c.digest, &c.pending, c.error, sizeof(c.error));
        break;
    case Task::Setup:
        c.result = nbt_manager_refresh_installed(c.fs, c.hmiRoot, nbt_system_remount, &c.changed,
                                                 c.error, sizeof(c.error));
        break;
    case Task::FilesScan:
        c.result = c.usb ? c.usb->scan() : -1;
        break;
    case Task::FilesImport:
        c.result = c.usb ? c.usb->import() : -1;
        break;
    case Task::SelfTest:
        c.result = selfTestPrepare(c.fs, c.selfTest);
        break;
    default:
        c.result = -1;
        break;
    }
    if (!c.result && (c.task == Task::VerifyNew || c.task == Task::VerifyInstalled)) {
        core::UniqueFd upload;
        int fd = c.fd;
        if (fd < 0) {
            upload.reset(nbt_fs_open(c.fs, NBT_FS_UPLOAD, c.app, NULL, NBT_FS_READ));
            fd = upload.get();
        }
        // Presentation is optional. A failed read yields a letter fallback, never stale art.
        (void)storage::savePresentation(c.fs, fd, c.pending);
    }
    closeOwned(c.fd);
    core::secureClear(c.digest, sizeof(c.digest));
    (void)nbt_monotonic_ms(&ended);
    c.elapsedMs = ended >= started ? ended - started : 0;
}

} // namespace worker
} // namespace nbt
