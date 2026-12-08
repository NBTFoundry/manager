// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_WORKER_UPDATE_BATCH_HPP
#define NBT_WORKER_UPDATE_BATCH_HPP

#include "nbt/package.h"
#include "nbt/worker/update_run.hpp"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

namespace nbt {
namespace worker {

/* "Update all" from a paired phone, all at once (PROTOCOL.md "Update
 * batches"): the phone announces how many packages follow, then sends them
 * one after the other. Each is checked as it arrives (signature, version,
 * permissions) and kept: an application's update as its upload, NBT Manager's
 * release (the batch's last) as NBT_FS_BATCH_RELEASE. Once the last is
 * checked, the car shows one review listing them all; the driver's Install
 * approves the list (APPROVE with the batch digest, the SHA-256 of the kept
 * packages' digests in order) and the worker installs them one after the
 * other, NBT Manager last. Only updates of installed applications and NBT
 * Manager join a batch; a package that fails its check is listed as such and
 * left out. The batch ends when the driver leaves its review, when its
 * session expires (ten minutes from its announcement while packages arrive),
 * when another phone sends a package, or once its last package is installed. */
static const unsigned kUpdateBatchMax = kUpdateRunMax;

enum class BatchPhase { None, Receiving, Review, Installing, Done };
enum class BatchOutcome { Kept, Rejected, Installed, Failed };

struct BatchEntry {
    char app[NBT_ID_MAX + 1] = {};
    bool manager = false;
    char installed[NBT_VERSION_MAX + 1] = {}; // the version it replaces
    char version[NBT_VERSION_MAX + 1] = {};   // the version it brings
    // The package the driver reviews: checked again just before its install,
    // which goes ahead only for these very bytes.
    unsigned char hash[32] = {};
    char developer[33] = {};
    unsigned permissions = 0, newPermissions = 0;
    BatchOutcome outcome = BatchOutcome::Kept;
    char message[128] = {}; // why it was left out, or how its install ended
};

struct UpdateBatch {
    BatchPhase phase = BatchPhase::None;
    char key[65] = {}; // the phone's key id
    unsigned total = 0;
    unsigned received = 0;            // packages sent so far, kept or not
    unsigned current = 0;             // the entry being installed
    bool uploading = false;           // the session's package is one of its own
    char naming[NBT_ID_MAX + 1] = {}; // the application it names, once read
    uint64_t untilMs = 0;
    BatchEntry entries[kUpdateBatchMax];
};

/* The phone's announcement: `count` packages (1 to 16) follow from `key`. */
inline bool updateBatchAnnounce(UpdateBatch &batch, const char *key, const char *count,
                                uint64_t nowMs) {
    unsigned n = 0;
    char end = 0;
    if (!key || !key[0] || strlen(key) >= sizeof(batch.key) || !count ||
        sscanf(count, "%2u%c", &n, &end) != 1 || n < 1 || n > kUpdateBatchMax || count[0] == '0') {
        return false;
    }
    batch = UpdateBatch();
    snprintf(batch.key, sizeof(batch.key), "%s", key);
    batch.total = n;
    batch.phase = BatchPhase::Receiving;
    batch.untilMs = nowMs + kUpdateRunMs;
    return true;
}

/* A package arrived from `key`: one of the batch's while it is still
 * receiving from that phone. */
inline bool updateBatchTakes(const UpdateBatch &batch, const char *key, uint64_t nowMs) {
    return batch.phase == BatchPhase::Receiving && key && !strcmp(batch.key, key) &&
           batch.received < batch.total && nowMs < batch.untilMs;
}

/* Entries kept, those installed and those that failed. */
inline unsigned updateBatchCount(const UpdateBatch &batch, BatchOutcome outcome) {
    unsigned n = 0;
    for (unsigned i = 0; i < batch.received; ++i) {
        n += batch.entries[i].outcome == outcome;
    }
    return n;
}

inline bool updateBatchHas(const UpdateBatch &batch, const char *app) {
    for (unsigned i = 0; i < batch.received; ++i) {
        if (batch.entries[i].outcome == BatchOutcome::Kept && !strcmp(batch.entries[i].app, app)) {
            return true;
        }
    }
    return false;
}

/* Its place among the kept entries (from 1) while installing; the number kept. */
inline unsigned updateBatchIndex(const UpdateBatch &batch) {
    unsigned n = 0;
    for (unsigned i = 0; i <= batch.current && i < batch.received; ++i) {
        n += batch.entries[i].outcome != BatchOutcome::Rejected;
    }
    return n;
}
inline unsigned updateBatchKept(const UpdateBatch &batch) {
    return batch.received - updateBatchCount(batch, BatchOutcome::Rejected);
}

} // namespace worker
} // namespace nbt

#endif
