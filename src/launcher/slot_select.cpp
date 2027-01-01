// SPDX-License-Identifier: MPL-2.0
#include "nbt/launcher/slot_select.hpp"

#include "nbt/log.h"
#include "nbt/manager_stage.h"

#include <errno.h>
#include <string.h>

namespace nbt {
namespace launcher {

namespace {

bool sameSlot(const nbt_manager_slot &a, const nbt_manager_slot *b) {
    return b && b->sequence && a.slot == b->slot && a.sequence == b->sequence &&
           !memcmp(a.release_hash, b->release_hash, sizeof(a.release_hash));
}

/* The record of an update could not be written (a full disk): the release before it, just verified,
 * runs as it is. The record stays, so the next opening tries again. Without this the manager did
 * not open at all until something else made room. */
void runPrevious(nbt_manager_state &state, const core::Status &why) {
    nbt_logf("%s (errno %d); the release before it runs", why.message(), why.code());
    state.active = state.previous;
    state.pending = 0;
    state.restarts = 0;
}

} // namespace

core::Status selectSlot(storage::ManagedRoot &root, SlotStore &store, nbt_manager_state &state,
                        bool &trial, const nbt_manager_slot *checked) {
    core::Status status = store.load(state);
    if (!status.ok()) {
        return status;
    }
    trial = false;
    if (state.pending) {
        if (!sameSlot(state.previous, checked) &&
            nbt_manager_verify_slot(root.legacy(), &state.previous)) {
            return core::Status::error(errno ? errno : EIO,
                                       "known-good manager slot verification failed");
        }
        if (state.pending == 2 || nbt_manager_verify_slot(root.legacy(), &state.active)) {
            status = store.rollback();
            if (!status.ok()) {
                runPrevious(state, status);
            } else {
                status = store.load(state);
                if (!status.ok()) {
                    return status;
                }
            }
        } else {
            status = store.trial();
            trial = status.ok();
            if (!trial) {
                runPrevious(state, status);
            }
        }
    }
    if (!trial && nbt_manager_verify_slot(root.legacy(), &state.active)) {
        return core::Status::error(errno ? errno : EIO, "active manager slot verification failed");
    }
    nbt_logf("slot %u verified, release %llu%s", state.active.slot,
             static_cast<unsigned long long>(state.active.sequence), trial ? " (trial)" : "");
    // Each selection gets fresh attempts; a trial keeps counting toward rollback.
    if (!trial && state.restarts) {
        // A full disk must not close the manager: the count stays, as in the supervisor.
        status = store.clearRestarts();
        if (!status.ok()) {
            nbt_logf("restart count kept: %s (errno %d)", status.message(), status.code());
        }
        state.restarts = 0;
        state.restart_epoch = 0;
    }
    return core::Status();
}

} // namespace launcher
} // namespace nbt
