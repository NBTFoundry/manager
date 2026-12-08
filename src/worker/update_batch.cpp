// SPDX-License-Identifier: MPL-2.0
/* "Update all" as one batch (update_batch.hpp, PROTOCOL.md "Update batches"):
 * each package kept once checked, one review, then the installs in order. */
#include "nbt/worker/worker.hpp"

#include "nbt/core/system.hpp"
#include "nbt/crypto/sha256.hpp"
#include "nbt/log.h"
#include "nbt/permissions.h"
#include "nbt/transaction.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

namespace nbt {
namespace worker {
namespace {

/* The text after "Package rejected: ", or the whole message. */
const char *reasonOf(const char *message) {
    static const char kPrefix[] = "Package rejected: ";
    return strncmp(message, kPrefix, sizeof(kPrefix) - 1) ? message : message + sizeof(kPrefix) - 1;
}

} // namespace

bool Worker::batchDigest(unsigned char digest[32]) const {
    const UpdateBatch &batch = state_.batch;
    crypto::Sha256 sha;
    for (unsigned i = 0; i < batch.received; ++i) {
        if (batch.entries[i].outcome != BatchOutcome::Rejected) {
            (void)sha.update(core::Span<const uint8_t>(batch.entries[i].hash, 32));
        }
    }
    return sha.finish(core::Span<uint8_t>(digest, 32)).ok();
}

/* The session's package passed its check: kept for the review, the session
 * free for the next one. */
void Worker::batchKeep(uint64_t nowMs) {
    UpdateBatch &batch = state_.batch;
    if (!batch.uploading) {
        return;
    }
    BatchEntry &entry = batch.entries[batch.received];
    entry = BatchEntry();
    snprintf(entry.app, sizeof(entry.app), "%s", state_.managerUpdate ? "manager" : state_.app);
    entry.manager = state_.managerUpdate;
    snprintf(entry.version, sizeof(entry.version), "%s", state_.pending.version);
    memcpy(entry.hash, state_.pending.package_hash, sizeof(entry.hash));
    memcpy(entry.developer, state_.developer, sizeof(entry.developer));
    entry.permissions = state_.permissions;
    entry.newPermissions = state_.newPermissions;
    nbt_installed installed;
    if (entry.manager) {
        snprintf(entry.installed, sizeof(entry.installed), "%s", state_.managerInstalled);
    } else if (!nbt_tx_installed(root_.legacy(), entry.app, &installed)) {
        snprintf(entry.installed, sizeof(entry.installed), "%s", installed.version);
    }
    if (entry.manager && nbt_fs_rename(root_.legacy(), NBT_FS_SESSION_UPLOAD, NBT_FS_BATCH_RELEASE,
                                       "manager", NULL)) {
        (void)reject("cannot keep the NBT Manager release");
        batchLeaveOut(nowMs);
        return;
    }
    entry.outcome = BatchOutcome::Kept;
    nbt_logf("update batch: %s %s kept (%u of %u)", entry.app, entry.version, batch.received + 1,
             batch.total);
    // Its upload stays where the install takes it: nothing of the session is removed.
    state_.session.end();
    state_.ended = Ended::None;
    state_.app[0] = 0;
    state_.generic = state_.newApp = state_.managerUpdate = false;
    memset(&state_.pending, 0, sizeof(state_.pending));
    state_.signer[0] = state_.developer[0] = 0;
    state_.permissions = state_.newPermissions = 0;
    state_.state = State::Idle;
    snprintf(state_.message, sizeof(state_.message), "Package checked");
    batch.uploading = false;
    ++batch.received;
    batchReceived(nowMs);
}

/* The session's package failed its check: listed, left out. Its upload is
 * gone already (reject). */
void Worker::batchLeaveOut(uint64_t nowMs) {
    UpdateBatch &batch = state_.batch;
    if (!batch.uploading) {
        return;
    }
    BatchEntry &entry = batch.entries[batch.received];
    entry = BatchEntry();
    snprintf(entry.app, sizeof(entry.app), "%s",
             state_.managerUpdate ? "manager"
             : state_.app[0]      ? state_.app
             : batch.naming[0]    ? batch.naming
                                  : "-");
    entry.manager = state_.managerUpdate;
    entry.outcome = BatchOutcome::Rejected;
    snprintf(entry.message, sizeof(entry.message), "%s", reasonOf(state_.message));
    nbt_logf("update batch: package %u of %u left out: %s", batch.received + 1, batch.total,
             entry.message);
    if (state_.newApp) {
        state_.app[0] = 0;
    }
    state_.generic = state_.newApp = state_.managerUpdate = false;
    batch.uploading = false;
    ++batch.received;
    batchReceived(nowMs);
}

/* Once the last package arrived: the review, or nothing to review. */
void Worker::batchReceived(uint64_t nowMs) {
    UpdateBatch &batch = state_.batch;
    if (batch.received < batch.total) {
        return;
    }
    if (!updateBatchKept(batch)) {
        batch.phase = BatchPhase::Done;
        snprintf(state_.message, sizeof(state_.message), "No update could be checked");
        state_.state = State::Failed;
        return;
    }
    if (!state_.session.start(nowMs).ok()) { // the review's time limit
        batchEnd();
        fail("cannot start session");
        return;
    }
    state_.app[0] = 0;
    batch.phase = BatchPhase::Review;
    state_.state = State::Verified;
    snprintf(state_.message, sizeof(state_.message), "Package verified; approve in iDrive");
}

/* The driver's Install on the batch's review: the installs begin. */
core::Status Worker::batchApprove(const unsigned char digest[32], uint64_t nowMs) {
    unsigned char expected[32];
    UpdateBatch &batch = state_.batch;
    if (batch.phase != BatchPhase::Review || state_.state != State::Verified || busy() ||
        state_.op != Operation::None || !state_.session.active(nowMs) || !digest ||
        !batchDigest(expected) ||
        !core::constantEqual(core::Span<const uint8_t>(digest, 32),
                             core::Span<const uint8_t>(expected, 32))) {
        return core::Status::error(EACCES, "approval rejected");
    }
    state_.session.end();
    batch.phase = BatchPhase::Installing;
    batch.current = 0;
    while (batch.entries[batch.current].outcome == BatchOutcome::Rejected) {
        ++batch.current;
    }
    nbt_logf("update batch: %u packages approved", updateBatchKept(batch));
    batchStart(nowMs);
    return core::Status();
}

/* The current entry: checked again, then installed without another review. */
void Worker::batchStart(uint64_t nowMs) {
    UpdateBatch &batch = state_.batch;
    const BatchEntry &entry = batch.entries[batch.current];
    state_.ended = Ended::None;
    if (entry.manager) {
        if (nbt_fs_rename(root_.legacy(), NBT_FS_BATCH_RELEASE, NBT_FS_SESSION_UPLOAD, "manager",
                          NULL) ||
            !state_.session.start(nowMs).ok()) {
            fail("cannot install the NBT Manager release");
            return;
        }
        state_.generic = true; // a rejection removes the session's upload
        if (!bindManager().ok()) {
            return; // rejected: its reason is the state's message
        }
        if (memcmp(state_.pending.package_hash, entry.hash, sizeof(entry.hash))) {
            fail("the package changed after its review");
            return;
        }
        state_.state = State::Verified;
        (void)approveManager(entry.hash, nowMs); // "NBT Manager <version> starts in a moment"
        return;
    }
    if (!selectApp(entry.app).ok() || !state_.session.start(nowMs).ok()) {
        if (state_.state != State::Failed) {
            fail("application unavailable");
        }
        return;
    }
    state_.generic = state_.newApp = state_.managerUpdate = false;
    state_.state = State::Session;
    state_.session.setUploaded(true);
    clearTask(task_);
    task_.task = Task::VerifyInstalled;
    snprintf(task_.app, sizeof(task_.app), "%s", entry.app);
    snprintf(state_.message, sizeof(state_.message), "Checking the package");
    startTask(nowMs);
}

/* Its check again, just before its install (finishTask): the reviewed bytes only. */
void Worker::batchChecked(uint64_t nowMs) {
    const BatchEntry &entry = state_.batch.entries[state_.batch.current];
    if (state_.state != State::Verified) {
        return; // rejected: the next poll moves on
    }
    if (memcmp(state_.pending.package_hash, entry.hash, sizeof(entry.hash))) {
        fail("the package changed after its review");
        return;
    }
    nbt_logf("update batch: %s %s (%u of %u) installing", entry.app, entry.version,
             updateBatchIndex(state_.batch), updateBatchKept(state_.batch));
    (void)approveUpdate(entry.hash, nowMs);
}

/* From the loop: the next entry once the current one ended, the batch's end
 * after the last; a batch that stopped receiving ends with its time. */
void Worker::batchAdvance(uint64_t nowMs) {
    UpdateBatch &batch = state_.batch;
    if (batch.phase == BatchPhase::Receiving && !batch.uploading && nowMs >= batch.untilMs) {
        nbt_logf("update batch: %u of %u packages arrived in time; ended", batch.received,
                 batch.total);
        batchEnd();
        return;
    }
    if (batch.phase != BatchPhase::Installing || busy() || state_.op != Operation::None ||
        (state_.state != State::Installed && state_.state != State::Failed)) {
        return;
    }
    BatchEntry &entry = batch.entries[batch.current];
    entry.outcome =
        state_.state == State::Installed ? BatchOutcome::Installed : BatchOutcome::Failed;
    snprintf(entry.message, sizeof(entry.message), "%s", state_.message);
    nbt_logf("update batch: %s %s", entry.app, state_.message);
    if (entry.manager) { // the last: it restarts NBT Manager
        batch.phase = BatchPhase::Done;
        return;
    }
    do {
        ++batch.current;
    } while (batch.current < batch.received &&
             batch.entries[batch.current].outcome == BatchOutcome::Rejected);
    if (batch.current < batch.received) {
        batchStart(nowMs);
        return;
    }
    batch.phase = BatchPhase::Done;
    state_.app[0] = 0;
    char failed[sizeof(state_.message)] = "";
    size_t used = 0;
    for (unsigned i = 0; i < batch.received; ++i) {
        const BatchEntry &e = batch.entries[i];
        // Those left out too: the phone learns their outcome only here.
        bool listed = e.outcome == BatchOutcome::Installed || !strcmp(e.app, "-");
        for (unsigned j = 0; j < i && !listed; ++j) {
            listed = batch.entries[j].outcome != BatchOutcome::Installed &&
                     !strcmp(batch.entries[j].app, e.app);
        }
        if (listed) {
            continue;
        }
        const int n =
            snprintf(failed + used, sizeof(failed) - used, "%s%s", used ? ", " : "", e.app);
        used = n > 0 && static_cast<size_t>(n) < sizeof(failed) - used
                   ? used + static_cast<size_t>(n)
                   : used;
    }
    state_.state = used ? State::Failed : State::Installed;
    snprintf(state_.message, sizeof(state_.message), used ? "Not installed: %s" : "%s",
             used ? failed : "Updates installed");
    nbt_logf("update batch: %u of %u installed", updateBatchCount(batch, BatchOutcome::Installed),
             batch.received);
}

/* Whether a package naming `app` joins the batch it is sent in: updates of
 * installed applications only, each once, NBT Manager last. */
core::Status Worker::batchAdmits(const char *app, int installed) {
    UpdateBatch &batch = state_.batch;
    snprintf(batch.naming, sizeof(batch.naming), "%s", app);
    if (!batch.uploading) {
        return core::Status();
    }
    if (!strcmp(app, "manager")) {
        return batch.received + 1 == batch.total ? core::Status()
                                                 : reject("NBT Manager comes last in Update all");
    }
    if (!installed) {
        return reject("Update all only updates installed applications");
    }
    return updateBatchHas(batch, app) ? reject("sent twice") : core::Status();
}

/* A Done batch (a new session) or one receiving or at its review (a cancel) ends. */
void Worker::batchClose(BatchPhase upTo) {
    const BatchPhase phase = state_.batch.phase;
    if ((upTo == BatchPhase::Done && phase == BatchPhase::Done) ||
        (upTo == BatchPhase::Review &&
         (phase == BatchPhase::Receiving || phase == BatchPhase::Review))) {
        batchEnd();
    }
}

/* Ends the batch; what it kept and did not install goes. */
void Worker::batchEnd() {
    UpdateBatch &batch = state_.batch;
    for (unsigned i = 0; i < batch.received; ++i) {
        const BatchEntry &e = batch.entries[i];
        if (e.outcome != BatchOutcome::Kept) {
            continue;
        }
        if (e.manager) {
            (void)nbt_fs_unlink(root_.legacy(), NBT_FS_BATCH_RELEASE, "manager", NULL);
        } else if (strcmp(e.app, state_.app) || !state_.updateLock.valid()) {
            (void)nbt_fs_unlink(root_.legacy(), NBT_FS_UPLOAD, e.app, NULL);
        }
    }
    batch = UpdateBatch();
}

} // namespace worker
} // namespace nbt
