// SPDX-License-Identifier: MPL-2.0
/* The self test's preparation (docs/self-test.md), on the worker's job: the
 * running slot's release, verified again against the manager key, carries
 * the bundled applications as named components: the first as a package, the
 * others as patches of its program (older releases: packages too). Each is
 * copied out, verified as a package against the manager key and installed
 * with signer "manager", unless the same one is installed already. */
#include "nbt/worker/self_test.hpp"

#include "nbt/app_faults.h"
#include "nbt/app_provision.h"
#include "nbt/app_remove.h"
#include "nbt/bundled.h"
#include "nbt/core/unique_fd.hpp"
#include "nbt/launcher/slot_verifier.hpp"
#include "nbt/log.h"
#include "nbt/log/crash_report.hpp"
#include "nbt/manager_store.h"
#include "nbt/package.h"
#include "nbt/package/package_verifier.hpp"
#include "nbt/package/patch.hpp"
#include "nbt/process/audio_mixer.hpp"
#include "nbt/release.h"
#include "nbt/signers.h"
#include "nbt/transaction.h"
#include "nbt/util.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

namespace nbt {
namespace worker {
namespace {

using core::UniqueFd;

int refuse(SelfTestPrepared &out, const char *reason) {
    snprintf(out.reason, sizeof(out.reason), "%s", reason);
    nbt_logf("self test: %s", reason);
    return -1;
}

/* The running slot's release, verified; its descriptor stays open in `fd`. */
int openRelease(nbt_fs *fs, UniqueFd &fd, nbt_release &release, SelfTestPrepared &out) {
    nbt_manager_state state;
    char compat[49], slot[2];
    if (nbt_manager_store_inspect(fs, &state) || state.active.slot > 1) {
        return refuse(out, "no manager state");
    }
    if (launcher::SlotVerifier::readProfileCompat(fs, compat)) {
        return refuse(out, "invalid manager profile");
    }
    snprintf(slot, sizeof(slot), "%u", state.active.slot);
    fd.reset(nbt_fs_open(fs, NBT_FS_MANAGER_SLOT_RELEASE, "manager", slot, NBT_FS_READ));
    UniqueFd key(nbt_fs_open(fs, NBT_FS_MANAGER_KEY, "manager", NULL, NBT_FS_READ));
    if (!fd.valid() || !key.valid()) {
        return refuse(out, "release unreadable");
    }
    char error[128] = "";
    if (nbt_release_verify(fd.get(), key.get(), compat, &release, error, sizeof(error))) {
        nbt_logf("self test: release: %s", error);
        return refuse(out, "release not verified");
    }
    if (!nbt_constant_equal(release.sha256, state.active.release_hash, 32)) {
        return refuse(out, "release is not the active one");
    }
    snprintf(out.version, sizeof(out.version), "%s", release.version);
    return 0;
}

/* The file is there no more. */
bool dropped(nbt_fs *fs, nbt_fs_path_kind kind) {
    return !nbt_fs_unlink(fs, kind, "manager", NULL) || errno == ENOENT;
}

bool failed(const char *app, const char *step, const char *error) {
    nbt_logf("self test: %s: %s: %s", app, step, error);
    return false;
}

/* The component in state/manager/bundled.nbt: the application's package, or a
 * patch that gives it. */
int copyComponent(nbt_fs *fs, int releaseFd, const nbt_release &release, unsigned index,
                  const char *app) {
    char error[128] = "";
    if (!dropped(fs, NBT_FS_MANAGER_BUNDLED)) {
        return -1;
    }
    UniqueFd out(nbt_fs_open(fs, NBT_FS_MANAGER_BUNDLED, "manager", NULL, NBT_FS_CREATE));
    if (!out.valid() ||
        nbt_release_copy_component(releaseFd, &release, index, out.get(), error, sizeof(error))) {
        failed(app, "copy", error);
        return -1;
    }
    return nbt_fs_open(fs, NBT_FS_MANAGER_BUNDLED, "manager", NULL, NBT_FS_READ);
}

/* The package a verified patch gives, in state/manager/bundled.made. The
 * release makes its patches from the first bundled application's program
 * (tools/bundled_apps.py), installed just before. */
int makePackage(nbt_fs *fs, int patchFd, const package::Patch &patch, const char *app) {
    UniqueFd base(nbt_fs_open(fs, NBT_FS_ACTIVE, nbt_bundled_apps[0].app, NULL, NBT_FS_READ));
    if (!dropped(fs, NBT_FS_MANAGER_BUNDLED_MADE) || !package::isPatchBase(base.get(), patch)) {
        failed(app, "patch", "not of the first application");
        return -1;
    }
    UniqueFd out(nbt_fs_open(fs, NBT_FS_MANAGER_BUNDLED_MADE, "manager", NULL, NBT_FS_CREATE));
    if (!out.valid()) {
        return -1;
    }
    const core::Status made = package::patchedPackage(patchFd, patch, base.get(), out.get());
    if (!made.ok()) {
        failed(app, "patch", made.message());
        return -1;
    }
    return nbt_fs_open(fs, NBT_FS_MANAGER_BUNDLED_MADE, "manager", NULL, NBT_FS_READ);
}

/* Whether this very package is installed. */
bool isInstalled(nbt_fs *fs, const char *app, const nbt_package &package) {
    char hash[65];
    nbt_installed record;
    return nbt_fs_exists(fs, NBT_FS_PROFILE, app, NULL) == 1 &&
           !nbt_tx_installed(fs, app, &record) &&
           !nbt_hex(package.payload_hash, 32, hash, sizeof(hash)) && !strcmp(record.sha256, hash) &&
           record.sequence == package.sequence;
}

/* Installs a bundled application, or keeps the same one. */
bool install(nbt_fs *fs, int releaseFd, const nbt_release &release, unsigned index,
             const char *app) {
    UniqueFd fd(copyComponent(fs, releaseFd, release, index, app));
    const core::Result<crypto::RsaPublicKey> key = package::signerKey(fs, NBT_SIGNER_MANAGER);
    if (!fd.valid() || !key.ok()) {
        return false;
    }
    if (package::isPatch(fd.get())) {
        const core::Result<package::Patch> patch = package::verifyPatch(fd.get(), key.value(), false);
        if (!patch.ok()) {
            return failed(app, "patch", patch.status().message());
        }
        if (!strcmp(patch.value().target.app, app) && isInstalled(fs, app, patch.value().target)) {
            return true;
        }
        fd.reset(makePackage(fs, fd.get(), patch.value(), app));
        if (!fd.valid()) {
            return false;
        }
    }
    // Its own compatibility id, as for any first install (nbt_app_install_new).
    char error[160] = "";
    nbt_package package;
    core::Result<nbt_package> named = package::PackageVerifier::peekApp(fd.get());
    if (!named.get() || package::verifyPackage(fd.get(), key.value(), app,
                                               named.value().compatibility, &package, error,
                                               sizeof(error))) {
        return failed(app, "package", error);
    }
    if (isInstalled(fs, app, package)) {
        return true;
    }
    const int present = nbt_fs_exists(fs, NBT_FS_PROFILE, app, NULL);
    if (present != 0 || nbt_fs_app_present(fs, app) > 0) {
        const int removed = nbt_app_remove(fs, app);
        if (removed != NBT_APP_REMOVED && removed != NBT_APP_REMOVE_MISSING) {
            nbt_logf("self test: %s: cannot replace it (%d, errno %d)", app, removed, errno);
            return false;
        }
    }
    if (nbt_app_install_new(fs, app, fd.get(), package.package_hash, NBT_SIGNER_MANAGER, error,
                            sizeof(error))) {
        return failed(app, "install", error);
    }
    nbt_logf("self test: %s %s installed", app, package.version);
    return true;
}

} // namespace

int selfTestPrepare(nbt_fs *fs, SelfTestPrepared &out) {
    memset(&out, 0, sizeof(out));
    UniqueFd fd;
    nbt_release release;
    if (openRelease(fs, fd, release, out)) {
        return -1;
    }
    for (unsigned i = 0; i < NBT_BUNDLED_COUNT; ++i) {
        const nbt_bundled_app &bundled = nbt_bundled_apps[i];
        const int index = nbt_release_find(&release, bundled.component);
        if (index < 0) {
            out.absent |= 1u << i;
            continue;
        }
        if (!install(fs, fd.get(), release, static_cast<unsigned>(index), bundled.app) ||
            nbt_app_fault_clear(fs, bundled.app) ||
            (nbt_fs_unlink(fs, NBT_FS_DATA_SELFTEST, bundled.app, NULL) && errno != ENOENT)) {
            out.failed |= 1u << i;
            continue;
        }
        // Reports of an earlier run would hide this one's (`crash`).
        if (log::clearCrashReports(fs, bundled.app)) {
            nbt_logf("self test: %s: old crash reports not removed (errno %d)", bundled.app, errno);
        }
        out.ready |= 1u << i;
    }
    if (!dropped(fs, NBT_FS_MANAGER_BUNDLED) || !dropped(fs, NBT_FS_MANAGER_BUNDLED_MADE)) {
        nbt_logf("self test: cannot remove the copied package (errno %d)", errno);
    }
    process::MixerState audio;
    if (process::mixerState(&audio)) { // counted on from here by the report
        out.audioGaps = audio.gaps;
        out.audioGrown = audio.grown;
    }
    return 0;
}

int selfTestReadyReply(const SelfTestPrepared &prepared, char *reply, size_t size) {
    int used = snprintf(reply, size, "SELFTEST\tready\t");
    for (unsigned i = 0; i < NBT_BUNDLED_COUNT && used > 0 && static_cast<size_t>(used) < size;
         ++i) {
        if (prepared.ready & (1u << i)) {
            used += snprintf(reply + used, size - static_cast<size_t>(used), "%s%s",
                             reply[used - 1] == '\t' ? "" : ",", nbt_bundled_apps[i].app);
        }
    }
    if (used < 0 || static_cast<size_t>(used) + 2 > size) {
        return -1;
    }
    reply[used] = '\n';
    reply[used + 1] = 0;
    return 0;
}

} // namespace worker
} // namespace nbt
