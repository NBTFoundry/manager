// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_LAUNCHER_SHIM_TRIAL_HPP
#define NBT_LAUNCHER_SHIM_TRIAL_HPP

#include "nbt/fs.h"
#include "nbt/launcher/hmi_restart.hpp"
#include "nbt/storage/hmi_env.hpp"

#include <stdio.h>

namespace nbt {
namespace launcher {

/* The capture shim, kept automatically (docs/hmi-restart.md). A new shim's
 * environment file covers one start: the shim deletes it when it loads into
 * iDrive. The first launcher job the plugin starts in a start of the head
 * unit (the phone's door, 15 s after the plugin; an opening; at the latest
 * --shim-check after 60 s) decides from the record, whether this iDrive has
 * the shim mapped and what the shim did with the file. Once a start reached
 * that check the file is written for storage::kShimStarts starts, which the
 * shim counts down: the car waking for a few seconds and going back to sleep
 * no longer leaves the next start without the shim (until 0.12.0 each such
 * wake-up did, and the sound of applications then kept iDrive's floor of 25).
 * A stock start after starts that did not reach their check counts as a
 * strike. */
static const unsigned kShimMaxStrikes = 3u;

struct ShimDecision {
    storage::ShimState state;
    unsigned strikes;
    int env;         // +1 write the environment file, -1 remove it, 0 leave it
    unsigned starts; // with +1: the starts it is written for
    const char *log;
};
/* `envStarts`: the file's count (0 none, as a new shim's). `first`: this is
 * known to be the start's first check, so a file the shim left as the manager
 * wrote it means the shim did not handle it. */
ShimDecision decideShimCheck(const storage::ShimRecord &record, bool loaded, bool envPresent,
                             unsigned envStarts = 0u, bool first = true);

/* The launcher's --shim-check, --shim on|off and --try-shim, with the car's
 * operations. Each prints one or more lines ("SHIM ...", "SHIM_TRIAL ..."). */
/* `early`: from another launcher job (--door, --autostart, --open): silent,
 * and nothing when this start was checked or cannot be marked. */
int shimCheck(nbt_fs *fs, const char *starterCfg, FILE *out, bool early = false);
int shimSwitch(nbt_fs *fs, const char *starterCfg, bool on, FILE *out);
int tryShim(nbt_fs *fs, const char *starterCfg, FILE *out);

/* The shim as this start of iDrive has it, read-only: for the self test
 * (`manager.shim`, docs/self-test.md). */
enum ShimStatus {
    ShimStatusNotInstalled, // no shim in iDrive's start
    ShimStatusNoIdrive,     // iDrive is not running (never off the car)
    ShimStatusLoaded,
    ShimStatusNotLoaded, // armed, but this iDrive started without it
    ShimStatusFailed,    // off after failed starts
    ShimStatusOff        // turned off by hand
};
ShimStatus decideShimStatus(bool installed, bool idrive, bool loaded, storage::ShimState state);
ShimStatus carShimStatus(nbt_fs *fs, const char *starterCfg);
/* At most 40 characters. */
const char *shimStatusText(ShimStatus status);
/* True only when iDrive is seen running with the plugin and without the shim
 * (never on a guess: an iDrive whose libraries cannot be read counts as
 * having it), and always on a unit with no shim (no starterCfg: the original
 * NBT). Tests: while the file NBT_TEST_NO_SHIM names exists. */
bool carRunsWithoutShim();

/* One start of iDrive with the shim, while connected. */
struct ShimTrialOps {
    HmiRestartOps restart;        // its beforeRun becomes envOn; afterRun is not used
    int (*envOn)(void *ctx);      // 0 or an errno, with restart.ctx
    int (*envOff)(void *ctx);     // 0 or an errno; also when the file is missing
    int (*envPresent)(void *ctx); // 1, 0, or -1
    bool (*shimLoaded)(void *ctx, pid_t pid);
    int (*setState)(void *ctx, storage::ShimState state); // 0 or an errno
};

static const unsigned kShimTrialWatchMs = 20000u;

/* Stops iDrive, writes the environment file, runs iDrive, then checks that the
 * new iDrive loaded the shim, deleted the file and still runs 20 s later: then
 * the shim is kept (armed again). If iDrive ends or does not come back, the
 * shim is marked failed and iDrive started again without it. Prints
 * "SHIM_TRIAL ..." lines; the last is "SHIM_TRIAL OK ..." on success. */
int runShimTrial(const ShimTrialOps &ops, FILE *out);

} // namespace launcher
} // namespace nbt

#endif
