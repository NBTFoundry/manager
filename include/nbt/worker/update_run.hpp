// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_WORKER_UPDATE_RUN_HPP
#define NBT_WORKER_UPDATE_RUN_HPP

#include <stdint.h>
#include <stdio.h>
#include <string.h>

namespace nbt {
namespace worker {

/* A run of updates a paired phone announced ("Update all", PROTOCOL.md
 * "Update runs"): the driver reviews and approves its first package on the
 * car, and that approval covers the run's other packages, each an update of an
 * installed application that asks for no new permission. Anything else in it
 * (a new application, a new permission, NBT Manager) is reviewed as always.
 * It ends with its last package, after ten minutes, when the driver refuses a
 * package or when another phone sends one. */
static const unsigned kUpdateRunMax = 16;        // as many as applications
static const uint64_t kUpdateRunMs = 10 * 60000; // from its announcement

struct UpdateRun {
    char key[65] = {};     // the phone's key id
    unsigned total = 0;    // packages announced
    unsigned left = 0;     // not yet uploaded
    bool current = false;  // the package in the session is one of its own
    bool approved = false; // the driver approved one of its packages
    uint64_t untilMs = 0;
};

/* The phone's announcement: `count` packages follow from `key`. */
inline bool updateRunAnnounce(UpdateRun &run, const char *key, const char *count, uint64_t nowMs) {
    unsigned n = 0;
    char end = 0;
    if (!key || !key[0] || strlen(key) >= sizeof(run.key) || !count ||
        sscanf(count, "%2u%c", &n, &end) != 1 || n < 2 || n > kUpdateRunMax || count[0] == '0') {
        return false;
    }
    run = UpdateRun();
    snprintf(run.key, sizeof(run.key), "%s", key);
    run.total = run.left = n;
    run.untilMs = nowMs + kUpdateRunMs;
    return true;
}

/* A package arrived from `key`: the run's next, or the end of the run. */
inline void updateRunUpload(UpdateRun &run, const char *key, uint64_t nowMs) {
    if (!run.left || !key || strcmp(run.key, key) || nowMs >= run.untilMs) {
        run = UpdateRun();
        return;
    }
    run.current = true;
    --run.left;
}

/* Its position in the run, from 1; 0 for a package outside a run. */
inline unsigned updateRunIndex(const UpdateRun &run) {
    return run.current ? run.total - run.left : 0;
}

} // namespace worker
} // namespace nbt

#endif
