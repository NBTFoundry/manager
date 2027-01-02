// SPDX-License-Identifier: MPL-2.0
/* Patches from a paired phone (PROTOCOL.md "Patch updates"). An application's
 * is checked and installed like its package (lifecycle/patch_upload.hpp); NBT
 * Manager's gives the release file itself, made here from the running
 * version's, which then goes the way of an uploaded one. A patch this car
 * cannot use, whatever the reason, is no failed update: nothing is shown for
 * it, and the phone, told "full", sends the full package. */
#include "nbt/signers.h"
#include "nbt/worker/worker.hpp"

#include "nbt/fs.h"
#include "nbt/log.h"
#include "nbt/manager_store.h"
#include "nbt/package/patch.hpp"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

namespace nbt {
namespace worker {
namespace {

int refuse(char *error, size_t size, const char *message) {
    snprintf(error, size, "%s", message);
    return -1;
}

int writeRelease(nbt_fs *fs, char *error, size_t size) {
    nbt_manager_state state;
    core::UniqueFd upload(nbt_fs_open(fs, NBT_FS_SESSION_UPLOAD, "manager", NULL, NBT_FS_READ));
    const core::Result<crypto::RsaPublicKey> key = package::signerKey(fs, NBT_SIGNER_MANAGER);
    if (!upload.valid() || !key.ok()) {
        return refuse(error, size, "cannot read the patch or the manager key");
    }
    const core::Result<package::Patch> patch =
        package::verifyPatch(upload.get(), key.value(), true);
    if (!patch.ok()) {
        return refuse(error, size, patch.status().message());
    }
    core::UniqueFd base;
    if (patch.value().baseSize) {
        if (nbt_manager_store_inspect(fs, &state) || state.pending) {
            return refuse(error, size, "NBT Manager's state does not allow it");
        }
        const char slot[2] = {static_cast<char>('0' + state.active.slot), 0};
        base.reset(nbt_fs_open(fs, NBT_FS_MANAGER_SLOT_RELEASE, "manager", slot, NBT_FS_READ));
        if (!package::isPatchBase(base.get(), patch.value())) {
            return refuse(error, size, "not a patch of the installed version");
        }
    }
    core::UniqueFd out(nbt_fs_open(fs, NBT_FS_SESSION_REBUILT, "manager", NULL, NBT_FS_CREATE));
    if (!out.valid()) {
        return refuse(error, size, "cannot write the release");
    }
    const core::Status applied =
        package::applyPatch(upload.get(), patch.value(), base.get(), out.get());
    if (!applied.ok()) {
        return refuse(error, size, applied.message());
    }
    return fsync(out.get()) ? refuse(error, size, "cannot write the release") : 0;
}

} // namespace

int rebuildManager(nbt_fs *fs, char *error, size_t size) {
    (void)nbt_fs_unlink(fs, NBT_FS_SESSION_REBUILT, "manager", NULL); // an interrupted one
    if (!writeRelease(fs, error, size) &&
        !nbt_fs_rename(fs, NBT_FS_SESSION_REBUILT, NBT_FS_SESSION_UPLOAD, "manager", NULL)) {
        return 0;
    }
    if (!error[0]) {
        (void)refuse(error, size, "cannot keep the release");
    }
    (void)nbt_fs_unlink(fs, NBT_FS_SESSION_REBUILT, "manager", NULL);
    return -1;
}

/* The upload is a patch: `manager` tells NBT Manager's from an application's. */
bool Worker::uploadIsPatch(bool &manager) {
    core::Result<core::UniqueFd> upload =
        root_.open(state_.generic ? NBT_FS_SESSION_UPLOAD : NBT_FS_UPLOAD,
                   state_.generic ? "manager" : state_.app, NULL, NBT_FS_READ);
    char app[NBT_ID_MAX + 1], version[NBT_VERSION_MAX + 1];
    manager = false;
    if (!upload.get() || !package::isPatch(upload.value().get())) {
        return false;
    }
    manager =
        !nbt_package_peek_arriving(upload.value().get(), app, version) && !strcmp(app, "manager");
    return true;
}

/* The session is free again: no package, nothing to review. */
void Worker::clearPackage(const char *message) {
    state_.session.end();
    state_.ended = Ended::None;
    state_.app[0] = 0;
    state_.generic = state_.newApp = state_.managerUpdate = state_.patch = false;
    memset(&state_.pending, 0, sizeof(state_.pending));
    state_.signer[0] = state_.developer[0] = 0;
    state_.permissions = state_.newPermissions = 0;
    state_.state = State::Idle;
    snprintf(state_.message, sizeof(state_.message), "%s", message);
}

/* The patch cannot be used here: its run or batch waits for the full package
 * in its place. */
void Worker::refusePatch(const char *reason) {
    nbt_logf("patch of %s refused: %s; the full package is asked for",
             state_.app[0]            ? state_.app
             : state_.batch.naming[0] ? state_.batch.naming
                                      : "-",
             reason);
    (void)removeUpload();
    updateRunAgain(state_.run);
    state_.batch.uploading = false;
    clearPackage("Session closed");
    state_.patchRefused = true;
}

/* The release a patch gave (or not): from here on an uploaded one. */
void Worker::managerRebuilt(uint64_t nowMs) {
    if (task_.result) {
        char reason[sizeof(task_.error)];
        snprintf(reason, sizeof(reason), "%s", task_.error);
        clearTask(task_);
        refusePatch(reason);
        return;
    }
    clearTask(task_);
    state_.patch = false;
    (void)checkUpload(nowMs);
}

} // namespace worker
} // namespace nbt
