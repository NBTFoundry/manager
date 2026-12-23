// SPDX-License-Identifier: MPL-2.0
/* The capture shim kept automatically: the check each start of iDrive gets,
 * turning it on or off by hand, and the trial's car operations
 * (docs/hmi-restart.md). */
#include "nbt/launcher/shim_trial.hpp"

#include "nbt/log.h"
#include "nbt/platform/build.hpp"
#include "nbt/platform/unit.hpp"

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

namespace nbt {
namespace launcher {

using storage::ShimRecord;
using storage::ShimState;

ShimDecision decideShimCheck(const ShimRecord &record, bool loaded, bool envPresent,
                             unsigned envStarts, bool first) {
    ShimDecision d = {record.state, record.strikes, 0, 1u, NULL};
    switch (record.state) {
    case storage::ShimFailed:
        d.log = "capture: shim off after failed starts (on again: another shim or Shim on)";
        return d;
    case storage::ShimOff:
        d.log = "capture: shim turned off";
        return d;
    case storage::ShimNone:
        d.state = storage::ShimArmed;
        d.strikes = 0;
        d.env = loaded ? 0 : +1;
        d.log = "capture: shim armed for iDrive's next start";
        if (!loaded) {
            return d;
        }
        break; // loaded without a record: judged as below
    default:
        break;
    }
    // What the shim does with its file as it loads: deletes one without a
    // count, counts one down otherwise. A file left as it was written is a
    // shim that could do neither, so nothing would stop it after a bad start.
    const bool untouched = envPresent && (envStarts == 0u || envStarts >= storage::kShimStarts);
    if (loaded && untouched && first) {
        d.state = storage::ShimFailed;
        d.env = -1;
        d.log = "capture: the shim left iDrive's environment file as it was; shim off";
    } else if (loaded) {
        d.state = storage::ShimKept;
        d.strikes = 0;
        d.env = +1;
        d.starts = storage::kShimStarts;
        d.log = "capture: iDrive runs with the shim; kept for its next starts";
    } else if (envPresent) {
        d.log = "capture: shim armed; iDrive has not started with it yet (after an update the "
                "head unit restarts once first)";
    } else if (record.strikes + 1u >= kShimMaxStrikes) {
        d.state = storage::ShimFailed;
        d.strikes = record.strikes + 1u;
        d.log = "capture: three times, starts with the shim ended before a check; shim off";
    } else {
        d.state = storage::ShimArmed;
        d.strikes = record.strikes + 1u;
        d.env = +1;
        d.log = "capture: starts with the shim ended before a check; trying it again";
    }
    return d;
}

namespace {

/* starter.cfg names the environment file and the shim is installed. */
bool installed(nbt_fs *fs, const char *starterCfg, unsigned char sha[32]) {
    return storage::starterConfigStateAt(starterCfg) == storage::StarterWithShim &&
           !storage::installedShimSha(fs, sha);
}

int errnoOr(int rc) {
    return rc ? (errno ? errno : EIO) : 0;
}

struct CarShim {
    nbt_fs *fs;
    unsigned char sha[32];
};

int envOn(void *c) {
    return errnoOr(storage::hmiEnvEnable(static_cast<CarShim *>(c)->fs));
}
int envOff(void *c) {
    return errnoOr(storage::hmiEnvDisable(static_cast<CarShim *>(c)->fs));
}
int envPresent(void *c) {
    return storage::hmiEnvPresent(static_cast<CarShim *>(c)->fs);
}
bool shimLoaded(void *, pid_t pid) {
    return processHasLibrary(pid, "libnbt-capture.so");
}
int setState(void *c, ShimState state) {
    CarShim &shim = *static_cast<CarShim *>(c);
    ShimRecord record;
    memset(&record, 0, sizeof(record));
    record.state = state;
    memcpy(record.sha, shim.sha, 32);
    return errnoOr(storage::shimRecordWrite(shim.fs, record));
}

/* Whether the iDrive that runs has the shim mapped (tests: whether the file
 * NBT_TEST_SHIM_LOADED names exists). */
bool hmiHasShim() {
#ifdef NBT_TESTING
    const char *mark = getenv("NBT_TEST_SHIM_LOADED");
    if (mark && *mark) {
        return !access(mark, F_OK);
    }
#endif
    const pid_t hmi = carRestartOps().findHmi(NULL);
    return hmi > 0 && processHasLibrary(hmi, "libnbt-capture.so");
}

} // namespace

int shimCheck(nbt_fs *fs, const char *starterCfg, FILE *out, bool early) {
    // One check per start of the head unit: the first launcher job the plugin
    // starts makes it, and the shim's file is written again at once. A check
    // after it would find the shim mapped and its file as written, which
    // reads as "the shim left it as it was".
    const int claimed = storage::shimStartChecked();
    if (early ? claimed != 1 : claimed == 0) {
        if (!early) {
            fprintf(out, "SHIM checked earlier in this start\n");
        }
        return 0;
    }
    unsigned char sha[32];
    if (!installed(fs, starterCfg, sha)) {
        if (!early) {
            fprintf(out, "SHIM not installed\n");
        }
        return 0;
    }
    if (early) {
        (void)nbt_log_open(fs, "launcher");
    }
    ShimRecord record;
    if (storage::shimRecordRead(fs, record) || memcmp(record.sha, sha, 32)) {
        memset(&record, 0, sizeof(record)); // unreadable or another shim's
    }
    const bool loaded = hmiHasShim();
    const int present = storage::hmiEnvPresent(fs);
    if (present < 0) {
        fprintf(out, "SHIM FAILED cannot check iDrive's environment file\n");
        return 1;
    }
    const int starts = present > 0 ? storage::hmiEnvStarts(fs) : 0;
    const ShimDecision d = decideShimCheck(
        record, loaded, present > 0, starts > 0 ? static_cast<unsigned>(starts) : 0u, claimed == 1);
    int rc = 0;
    if (d.env > 0) {
        rc |= storage::hmiEnvEnable(fs, d.starts);
    } else if (d.env < 0) {
        rc |= storage::hmiEnvDisable(fs);
    }
    if (d.state != record.state || d.strikes != record.strikes) {
        ShimRecord next = record;
        next.state = d.state;
        next.strikes = d.strikes;
        memcpy(next.sha, sha, 32);
        rc |= storage::shimRecordWrite(fs, next);
    }
    nbt_logf("%s%s", d.log, rc ? " (could not be saved)" : "");
    fprintf(out, "SHIM %s\n", d.log);
    return rc ? 1 : 0;
}

ShimStatus decideShimStatus(bool installed, bool idrive, bool loaded, storage::ShimState state) {
    if (!installed) {
        return ShimStatusNotInstalled;
    }
    if (!idrive) {
        return ShimStatusNoIdrive;
    }
    if (loaded) {
        return ShimStatusLoaded;
    }
    return state == storage::ShimFailed ? ShimStatusFailed
           : state == storage::ShimOff  ? ShimStatusOff
                                        : ShimStatusNotLoaded;
}

ShimStatus carShimStatus(nbt_fs *fs, const char *starterCfg) {
    unsigned char sha[32];
    const bool known = fs && starterCfg && installed(fs, starterCfg, sha);
    ShimRecord record;
    if (!known || storage::shimRecordRead(fs, record) || memcmp(record.sha, sha, 32)) {
        memset(&record, 0, sizeof(record));
    }
    const pid_t hmi = carRestartOps().findHmi(NULL);
    return decideShimStatus(known, hmi > 0, hmi > 0 && processHasLibrary(hmi, "libnbt-capture.so"),
                            record.state);
}

bool carRunsWithoutShim() {
#if !NBT_EVO_ONLY // Evo's car build stays as it was
    // A unit with no shim (the original NBT): iDrive never has one, no guess.
    if (!platform::unit().starterCfg) {
        return true;
    }
#endif
#ifdef NBT_TESTING
    const char *mark = getenv("NBT_TEST_NO_SHIM");
    return mark && *mark && !access(mark, F_OK);
#else
    const pid_t hmi = carRestartOps().findHmi(NULL);
    return hmi > 0 && processHasLibrary(hmi, "libNbtManager.so") &&
           !processHasLibrary(hmi, "libnbt-capture.so");
#endif
}

const char *shimStatusText(ShimStatus status) {
    switch (status) {
    case ShimStatusLoaded:
        return "loaded";
    case ShimStatusNotLoaded:
        return "not in this start; armed for the next";
    case ShimStatusFailed:
        return "off after failed starts";
    case ShimStatusOff:
        return "turned off";
    case ShimStatusNoIdrive:
        return "no iDrive";
    case ShimStatusNotInstalled:
        break;
    }
    return "not installed";
}

int shimSwitch(nbt_fs *fs, const char *starterCfg, bool on, FILE *out) {
    unsigned char sha[32];
    const bool known = installed(fs, starterCfg, sha);
    if (on) {
        if (!known) {
            fprintf(out, "SHIM FAILED no shim installed in iDrive's start: run Update\n");
            return 1;
        }
        if (storage::shimArm(fs, sha)) {
            fprintf(out, "SHIM FAILED the shim could not be armed\n");
            return 1;
        }
        nbt_logf("capture: shim turned on");
        fprintf(out, "SHIM ON armed for iDrive's next start, kept once that start is checked\n");
        return 0;
    }
    CarShim shim;
    shim.fs = fs;
    memcpy(shim.sha, sha, 32);
    if (storage::hmiEnvDisable(fs) || (known && setState(&shim, storage::ShimOff))) {
        fprintf(out, "SHIM FAILED the shim could not be turned off\n");
        return 1;
    }
    nbt_logf("capture: shim turned off");
    fprintf(out, "SHIM OFF iDrive starts without the shim from its next start\n");
    return 0;
}

int tryShim(nbt_fs *fs, const char *starterCfg, FILE *out) {
    CarShim shim;
    shim.fs = fs;
    if (!installed(fs, starterCfg, shim.sha)) {
        fprintf(out, "SHIM_TRIAL FAILED no shim installed in iDrive's start: run Update first\n");
        return 1;
    }
    ShimTrialOps ops;
    ops.restart = carRestartOps();
    ops.restart.ctx = &shim;
    ops.envOn = &envOn;
    ops.envOff = &envOff;
    ops.envPresent = &envPresent;
    ops.shimLoaded = &shimLoaded;
    ops.setState = &setState;
    const int rc = runShimTrial(ops, out);
    nbt_logf("capture: shim trial %s", rc ? "failed" : "passed");
    return rc;
}

} // namespace launcher
} // namespace nbt
