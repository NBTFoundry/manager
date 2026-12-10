// SPDX-License-Identifier: MPL-2.0
/* The GUI's view of a phone's update batch (PROTOCOL.md "Update batches"):
 * STATUS while it is under way and BATCH, its packages. */
#include "nbt/core/span.hpp"
#include "nbt/core/text.hpp"
#include "nbt/worker/control_protocol.hpp"
#include "nbt/worker/ipc_dispatcher.hpp"

#include <errno.h>
#include <stdio.h>
#include <string.h>

namespace nbt {
namespace worker {

/* STATUS while a batch is under way (update_batch.hpp): while it arrives a
 * session ("Checking the package", then "Package checked") with
 * `recv:<received>:<count>`, the one being checked counted, its review (state 2 with the batch
 * digest and `batch:<count>`), each install as state 3 with `run:<index>:<count>` until the last,
 * then its outcome with `batch:<count>:<installed>`. False: the worker's own state says it. */
core::Result<bool> IpcDispatcher::batchStatus(char *output, size_t size) {
    const WorkerState &state = worker_.state();
    const UpdateBatch &batch = state.batch;
    const unsigned kept = updateBatchKept(batch);
    int n = 0;
    if (batch.phase == BatchPhase::Receiving) {
        n = snprintf(output, size, "STATUS\t1\t-\t-\t-\t0\t-\t%s\t-\tperm:0:0\trecv:%u:%u\n",
                     state.message[0] ? state.message : "-",
                     batch.received + (batch.uploading ? 1u : 0u), batch.total);
    } else if (batch.phase == BatchPhase::Review && state.state == State::Verified) {
        unsigned char digest[32];
        char hex[65];
        if (!worker_.batchDigest(digest) ||
            !core::hexEncode(core::Span<const uint8_t>(digest, 32), core::Span<char>(hex, 65))
                 .ok()) {
            return core::Result<bool>::failure(core::Status::error(EIO, "batch digest"));
        }
        n = snprintf(output, size, "STATUS\t2\t-\t-\t-\t0\t%s\t%s\t-\tperm:0:0\tbatch:%u\n", hex,
                     state.message, kept);
    } else if (batch.phase == BatchPhase::Installing) {
        const BatchEntry &e = batch.entries[batch.current];
        char hex[65];
        if (!core::hexEncode(core::Span<const uint8_t>(e.hash, 32), core::Span<char>(hex, 65))
                 .ok()) {
            return core::Result<bool>::failure(core::Status::error(EIO, "batch digest"));
        }
        // Its own outcome is the next one's start: still installing.
        const bool settled = state.state == State::Installed || state.state == State::Failed;
        n = snprintf(output, size, "STATUS\t3\t%s\t%s\t%s\t0\t%s\t%s\t-\tperm:0:0\trun:%u:%u\n",
                     e.app, e.installed[0] ? e.installed : "-", e.version[0] ? e.version : "-", hex,
                     settled || !state.message[0] ? "Installing update" : state.message,
                     updateBatchIndex(batch), kept);
    } else if (batch.phase == BatchPhase::Done &&
               (state.state == State::Installed || state.state == State::Failed)) {
        n = snprintf(output, size, "STATUS\t%d\t%s\t-\t-\t0\t-\t%s\t-\tperm:0:0\tbatch:%u:%u\n",
                     static_cast<int>(state.state), state.app[0] ? state.app : "-",
                     state.message[0] ? state.message : "-", kept,
                     updateBatchCount(batch, BatchOutcome::Installed));
    } else {
        return core::Result<bool>::success(false);
    }
    if (n < 0 || static_cast<size_t>(n) >= size) {
        return core::Result<bool>::failure(core::Status::error(ERANGE, "status too large"));
    }
    return core::Result<bool>::success(true);
}

/* BATCH: the batch's packages for its review and its outcome, in order:
 * `BATCH\t<count>` then `\t<app>|<installed>|<version>|<added permissions>|
 * <developer>|<outcome>` each, the outcome `kept`, `installed`, `failed` or
 * `left:<reason>`; `-` for none. */
core::Status IpcDispatcher::handleBatch() {
    const UpdateBatch &batch = worker_.state().batch;
    char list[1800];
    int n = snprintf(list, sizeof(list), "BATCH\t%u", batch.received);
    size_t used = n > 0 ? static_cast<size_t>(n) : 0;
    for (unsigned i = 0; i < batch.received && n > 0 && used < sizeof(list); ++i) {
        const BatchEntry &e = batch.entries[i];
        char reason[41];
        snprintf(reason, sizeof(reason), "%s", e.message);
        for (char *c = reason; *c; ++c) {
            *c = *c == '|' || *c == '\t' || *c < 32 || *c > 126 ? ' ' : *c;
        }
        char perms[24] = "0";
        if (e.newPermissions) {
            snprintf(perms, sizeof(perms), "%x", e.newPermissions);
        }
        const char *outcome = e.outcome == BatchOutcome::Kept        ? "kept"
                              : e.outcome == BatchOutcome::Installed ? "installed"
                              : e.outcome == BatchOutcome::Failed    ? "failed"
                                                                     : "left:";
        n = snprintf(list + used, sizeof(list) - used, "\t%s|%s|%s|%s|%s|%s%s", e.app,
                     e.installed[0] ? e.installed : "-", e.version[0] ? e.version : "-", perms,
                     e.developer[0] ? e.developer : "-", outcome,
                     e.outcome == BatchOutcome::Rejected ? (reason[0] ? reason : "-") : "");
        used += n > 0 ? static_cast<size_t>(n) : 0;
    }
    if (n < 0 || used >= sizeof(list) || used + 2 > sizeof(list)) {
        return core::Status::error(ERANGE, "batch list too large");
    }
    list[used] = '\n';
    list[used + 1] = 0;
    return control_.respond(list);
}

} // namespace worker
} // namespace nbt
