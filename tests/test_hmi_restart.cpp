// SPDX-License-Identifier: MPL-2.0
/* The iDrive-only restart and the shim trial against a fake process manager. */
#include "nbt/launcher/hmi_restart.hpp"
#include "nbt/launcher/plugin_status.hpp"
#include "nbt/launcher/shim_trial.hpp"
#include "nbt/storage/unit_storage.hpp"

#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

using nbt::launcher::HmiRestartOps;
using nbt::launcher::runHmiRestart;
using nbt::launcher::runShimTrial;
using nbt::launcher::ShimTrialOps;
using nbt::storage::ShimRecord;
using nbt::storage::ShimState;

namespace {

struct Fake {
    pid_t running;         // the HmiMain3D pid, 0 when none
    pid_t next;            // the pid RUN starts
    unsigned stopTakesMs;  // after STOP, when HmiMain3D ends (0: never)
    unsigned startTakesMs; // after RUN, when the new one appears (0: never)
    int stopError, runError;
    uint64_t now, stopAt, runAt;
    unsigned stops, runs;
    bool stopping, starting;
    // The environment file and the process manager reading it at each start.
    bool env, envIgnored, withShim, envWhileRunning;
    bool keepsEnv; // the loaded shim does not delete the file
    int envOnError, envOffError;
    unsigned dieMs; // with the shim, iDrive ends this long after starting (0: never)
    uint64_t startedAt;
    ShimState state; // the last state recorded
};

void advance(Fake &f) {
    if (f.stopping && f.stopTakesMs && f.now >= f.stopAt + f.stopTakesMs) {
        f.running = 0;
        f.stopping = false;
    }
    if (f.starting && f.startTakesMs && !f.running && f.now >= f.runAt + f.startTakesMs) {
        f.running = f.next++;
        f.starting = false;
        f.withShim = f.env && !f.envIgnored;
        f.env = f.env && (!f.withShim || f.keepsEnv); // the shim deletes it when loaded
        f.startedAt = f.now;
    }
    if (f.running && f.withShim && f.dieMs && f.now >= f.startedAt + f.dieMs) {
        f.running = 0;
    }
}
pid_t findHmi(void *c) {
    Fake &f = *static_cast<Fake *>(c);
    advance(f);
    return f.running;
}
bool alive(void *c, pid_t pid) {
    Fake &f = *static_cast<Fake *>(c);
    advance(f);
    return f.running == pid;
}
int request(void *c, uint32_t command) {
    Fake &f = *static_cast<Fake *>(c);
    if (command == nbt::launcher::kStarterStop) {
        ++f.stops;
        f.stopping = !f.stopError;
        f.stopAt = f.now;
        return f.stopError;
    }
    assert(command == nbt::launcher::kStarterRun);
    ++f.runs;
    f.starting = !f.runError;
    f.runAt = f.now;
    return f.runError;
}
uint64_t nowMs(void *c) {
    return static_cast<Fake *>(c)->now;
}
void sleepMs(void *c, unsigned ms) {
    static_cast<Fake *>(c)->now += ms;
}

int envOn(void *c) {
    Fake &f = *static_cast<Fake *>(c);
    f.envWhileRunning = f.envWhileRunning || f.running == 100; // the iDrive being stopped
    f.env = !f.envOnError;
    return f.envOnError;
}
int envOff(void *c) {
    Fake &f = *static_cast<Fake *>(c);
    f.env = f.env && f.envOffError;
    return f.envOffError;
}
bool shimLoaded(void *c, pid_t pid) {
    Fake &f = *static_cast<Fake *>(c);
    advance(f);
    return f.running == pid && f.withShim;
}
int envPresent(void *c) {
    return static_cast<Fake *>(c)->env ? 1 : 0;
}
int setState(void *c, ShimState state) {
    static_cast<Fake *>(c)->state = state;
    return 0;
}

HmiRestartOps restartOps(Fake &f) {
    const HmiRestartOps ops = {&findHmi, &alive, &request, &nowMs, &sleepMs, &f, NULL, NULL};
    return ops;
}

int trial(Fake &f, char *text, size_t size) {
    ShimTrialOps ops;
    ops.restart = restartOps(f);
    ops.envOn = &envOn;
    ops.envOff = &envOff;
    ops.envPresent = &envPresent;
    ops.shimLoaded = &shimLoaded;
    ops.setState = &setState;
    FILE *out = fmemopen(text, size, "w");
    assert(out);
    const int rc = runShimTrial(ops, out);
    fclose(out);
    return rc;
}

int run(Fake &f, char *text, size_t size) {
    const HmiRestartOps ops = restartOps(f);
    FILE *out = fmemopen(text, size, "w");
    assert(out);
    const int rc = runHmiRestart(ops, out);
    fclose(out);
    return rc;
}

Fake fake() {
    Fake f;
    memset(&f, 0, sizeof(f));
    f.running = 100;
    f.next = 200;
    f.stopTakesMs = 800;
    f.startTakesMs = 1500;
    f.now = 5000;
    return f;
}

} // namespace

/* Starts of the head unit, one after the other, as the shim and the check
 * treat iDrive's environment file. `long_`: the start reached its check. */
namespace {

struct Car {
    nbt::storage::ShimRecord record;
    bool env;        // the file is there
    unsigned starts; // its count; 0: none
    bool loaded;     // this start has the shim

    void start(bool long_) {
        loaded = env;
        if (env && starts >= 2) { // the shim, loading: counted
            --starts;
        } else if (env) { // or deleted
            env = false;
            starts = 0;
        }
        if (!long_) {
            return;
        }
        const nbt::launcher::ShimDecision d =
            nbt::launcher::decideShimCheck(record, loaded, env, starts);
        record.state = d.state;
        record.strikes = d.strikes;
        if (d.env > 0) {
            env = true;
            starts = d.starts > 1 ? d.starts : 0;
        } else if (d.env < 0) {
            env = false;
            starts = 0;
        }
    }
};

Car armedCar() {
    Car car;
    memset(&car, 0, sizeof(car));
    car.record.state = nbt::storage::ShimArmed;
    car.env = true; // a new shim: one start
    return car;
}

void shimStartSequences() {
    using nbt::storage::kShimStarts;
    // Every pattern of 14 starts after the shim's first checked one, short
    // wake-ups included. With at most two short starts in a row, every start
    // has the shim; whatever the pattern, never more than kShimStarts starts
    // in a row have it without a check, and it is never turned off while
    // long starts keep coming with it.
    for (unsigned pattern = 0; pattern < (1u << 14); ++pattern) {
        Car car = armedCar();
        car.start(true);
        assert(car.loaded && car.record.state == nbt::storage::ShimKept && car.env &&
               car.starts == kShimStarts);
        unsigned shortRun = 0, maxShortRun = 0, unchecked = 0;
        bool always = true;
        for (unsigned i = 0; i < 14; ++i) {
            const bool long_ = (pattern >> i) & 1u;
            car.start(long_);
            always = always && car.loaded;
            unchecked = car.loaded && !long_ ? unchecked + 1 : 0;
            assert(unchecked <= kShimStarts);
            shortRun = long_ ? 0 : shortRun + 1;
            maxShortRun = shortRun > maxShortRun ? shortRun : maxShortRun;
            assert(car.record.state != nbt::storage::ShimOff);
        }
        if (maxShortRun < kShimStarts) {
            assert(always && car.record.state == nbt::storage::ShimKept);
        }
        // A long start, then another: the shim is back whatever came before,
        // unless stock starts were the only long ones three times in a row.
        car.start(true);
        car.start(true);
        assert(car.loaded || car.record.state == nbt::storage::ShimFailed);
    }
    // A new shim that stops iDrive (its starts never reach a check, the stock
    // ones do): one bad start at a time, off after three.
    Car car = armedCar();
    unsigned bad = 0, row = 0, worst = 0;
    for (unsigned i = 0; i < 12; ++i) {
        const bool withShim = car.env;
        car.start(!withShim);
        bad += withShim;
        row = withShim ? row + 1 : 0;
        worst = row > worst ? row : worst;
    }
    assert(bad == 3 && worst == 1 && car.record.state == nbt::storage::ShimFailed && !car.env);
    // A kept shim that starts to: three bad starts in a row at most, then one
    // at a time, off after five.
    car = armedCar();
    car.start(true);
    bad = row = worst = 0;
    for (unsigned i = 0; i < 16; ++i) {
        const bool withShim = car.env;
        car.start(!withShim);
        bad += withShim;
        row = withShim ? row + 1 : 0;
        worst = row > worst ? row : worst;
    }
    assert(bad == kShimStarts + 2 && worst == kShimStarts &&
           car.record.state == nbt::storage::ShimFailed && !car.env);
}

/* The EntryNav2 plugin's guard: how many starts in a row it takes before one goes without. */
int startsBeforeRefusal(bool sameBoot, int &count) {
    bool allowed = true;
    int starts = 0;
    while (allowed && starts < 100) {
        count = nbt::storage::pluginStartCount(count, starts && sameBoot, allowed);
        assert(count >= 0 && count <= 9); // one digit in the file
        starts += allowed;
    }
    return starts;
}

void testPluginStarts() {
    int count = 0;
    assert(startsBeforeRefusal(true, count) == 3); // iDrive ends each time
    bool allowed = false;
    count = nbt::storage::pluginStartCount(count, true, allowed);
    assert(allowed); // then one more is tried
    count = nbt::storage::pluginStartCount(count, true, allowed);
    assert(!allowed);
    count = 0;
    assert(startsBeforeRefusal(false, count) == 6); // the unit restarted each time
}

} // namespace

int main() {
    testPluginStarts();
    char text[1024];
    Fake f = fake();
    assert(run(f, text, sizeof(text)) == 0);
    assert(strstr(text, "HMI_RESTART stopped after 800 ms") &&
           strstr(text, "HMI_RESTART OK HmiMain3D pid 200"));
    assert(f.stops == 1 && f.runs == 1 && f.running == 200);

    f = fake(); // not running: nothing requested
    f.running = 0;
    assert(run(f, text, sizeof(text)) == 1 && strstr(text, "is not running") && !f.stops &&
           !f.runs);

    f = fake(); // STOP refused: nothing changed, RUN never sent
    f.stopError = EACCES;
    assert(run(f, text, sizeof(text)) == 1 && strstr(text, "STOP request: errno 13") && !f.runs);

    f = fake(); // never stops: RUN is still requested, then failure
    f.stopTakesMs = 0;
    assert(run(f, text, sizeof(text)) == 1);
    assert(strstr(text, "still running after 10000 ms; requesting RUN anyway") && f.runs == 1);

    f = fake(); // stopped but never comes back within 30 s
    f.startTakesMs = 0;
    assert(run(f, text, sizeof(text)) == 1 && strstr(text, "did not start within 30 s"));

    f = fake(); // RUN refused after a stop
    f.runError = EIO;
    assert(run(f, text, sizeof(text)) == 1 && strstr(text, "RUN request: errno 5"));

    char log[2048];
    f = fake(); // passes: written after the stop, deleted by the shim, then armed again
    assert(trial(f, log, sizeof(log)) == 0);
    assert(strstr(log, "loaded the shim; watching it for 20 s") && strstr(log, "SHIM_TRIAL OK"));
    assert(f.env && !f.envWhileRunning && f.withShim && f.state == nbt::storage::ShimKept);
    assert(f.running == 200);

    f = fake(); // the process manager did not read the file: it stays armed, iDrive as is
    f.envIgnored = true;
    assert(trial(f, log, sizeof(log)) == 1 && strstr(log, "started without the shim"));
    assert(f.env && !f.state && f.running == 200 && f.runs == 1);

    f = fake(); // iDrive ends with the shim: failed, started again without it
    f.dieMs = 3000;
    assert(trial(f, log, sizeof(log)) == 1);
    assert(strstr(log, "ended after 3000 ms") && strstr(log, "back without the shim, pid 201"));
    assert(!f.env && !f.withShim && f.state == nbt::storage::ShimFailed && f.running == 201);

    f = fake(); // the shim leaves the file: a failed start would repeat, so off
    f.keepsEnv = true;
    assert(trial(f, log, sizeof(log)) == 1 && strstr(log, "did not delete"));
    assert(!f.env && f.state == nbt::storage::ShimFailed && f.running == 200);

    f = fake(); // the file cannot be written: iDrive still comes back, without the shim
    f.envOnError = ENOSPC;
    assert(trial(f, log, sizeof(log)) == 1 && strstr(log, "preparing the start failed: errno 28"));
    assert(f.running == 200 && !f.withShim && !f.state);

    f = fake(); // iDrive not running: nothing requested, no file
    f.running = 0;
    assert(trial(f, log, sizeof(log)) == 1 && !f.stops && !f.runs && !f.env);

    f = fake(); // iDrive never comes back after the trial's RUN: failed, run again without it
    f.startTakesMs = 0;
    assert(trial(f, log, sizeof(log)) == 1 && strstr(log, "did not come back") && !f.env);
    assert(f.state == nbt::storage::ShimFailed);

    // The check each start of the head unit gets.
    using nbt::launcher::decideShimCheck;
    using nbt::launcher::ShimDecision;
    using nbt::storage::kShimStarts;
    ShimRecord r;
    memset(&r, 0, sizeof(r));
    r.state = nbt::storage::ShimArmed;
    // A new shim deleted its file and iDrive runs: kept, written for three starts.
    ShimDecision d = decideShimCheck(r, true, false);
    assert(d.state == nbt::storage::ShimKept && d.strikes == 0 && d.env == 1 &&
           d.starts == kShimStarts);
    d = decideShimCheck(r, false, true); // not read yet (no restart since the update)
    assert(d.state == nbt::storage::ShimArmed && d.env == 0);
    d = decideShimCheck(r, false, false); // a start with it ended early: again, for one start
    assert(d.state == nbt::storage::ShimArmed && d.strikes == 1 && d.env == 1 && d.starts == 1);
    r.strikes = 1;
    r.state = nbt::storage::ShimKept;
    d = decideShimCheck(r, false, false); // twice: again
    assert(d.state == nbt::storage::ShimArmed && d.strikes == 2 && d.env == 1 && d.starts == 1);
    r.strikes = 2;
    d = decideShimCheck(r, false, false); // three times: off
    assert(d.state == nbt::storage::ShimFailed && d.strikes == 3 && d.env == 0);
    d = decideShimCheck(r, true, false); // a good start clears the strikes
    assert(d.state == nbt::storage::ShimKept && d.strikes == 0 && d.env == 1);
    // A kept shim counted its start (3 -> 2, or 2 -> 1 after a short wake-up):
    // kept, written for three again.
    for (unsigned left = 1; left < kShimStarts; ++left) {
        d = decideShimCheck(r, true, true, left);
        assert(d.state == nbt::storage::ShimKept && d.strikes == 0 && d.env == 1 &&
               d.starts == kShimStarts);
    }
    // Loaded, and the file as the manager wrote it (no count, or the full
    // count): the shim could neither delete nor count. Off, file removed.
    d = decideShimCheck(r, true, true, 0);
    assert(d.state == nbt::storage::ShimFailed && d.env == -1);
    d = decideShimCheck(r, true, true, kShimStarts);
    assert(d.state == nbt::storage::ShimFailed && d.env == -1);
    // ... unless this may be a second check of the same start (no mark).
    d = decideShimCheck(r, true, true, kShimStarts, false);
    assert(d.state == nbt::storage::ShimKept && d.env == 1);
    r.state = nbt::storage::ShimFailed;
    d = decideShimCheck(r, true, false); // failed or off: left alone
    assert(d.state == nbt::storage::ShimFailed && d.env == 0);
    r.state = nbt::storage::ShimOff;
    d = decideShimCheck(r, false, false);
    assert(d.state == nbt::storage::ShimOff && d.env == 0);
    memset(&r, 0, sizeof(r)); // no record: armed
    d = decideShimCheck(r, false, false);
    assert(d.state == nbt::storage::ShimArmed && d.env == 1 && d.starts == 1);

    shimStartSequences();

    // The self test's `manager.shim`.
    using nbt::launcher::decideShimStatus;
    assert(decideShimStatus(false, true, false, nbt::storage::ShimNone) ==
           nbt::launcher::ShimStatusNotInstalled);
    assert(decideShimStatus(true, false, false, nbt::storage::ShimArmed) ==
           nbt::launcher::ShimStatusNoIdrive);
    assert(decideShimStatus(true, true, true, nbt::storage::ShimArmed) ==
           nbt::launcher::ShimStatusLoaded);
    assert(decideShimStatus(true, true, false, nbt::storage::ShimKept) ==
           nbt::launcher::ShimStatusNotLoaded);
    assert(decideShimStatus(true, true, false, nbt::storage::ShimFailed) ==
           nbt::launcher::ShimStatusFailed);
    assert(decideShimStatus(true, true, false, nbt::storage::ShimOff) ==
           nbt::launcher::ShimStatusOff);
    assert(strlen(nbt::launcher::shimStatusText(nbt::launcher::ShimStatusNotLoaded)) <= 40);
    assert(nbt::launcher::carShimStatus(NULL, NULL) == nbt::launcher::ShimStatusNotInstalled);

    using nbt::launcher::decidePluginStatus;
    using nbt::launcher::PluginStatus;
    // No installed plugin, or iDrive not running: never a coding verdict.
    assert(decidePluginStatus(false, true, false, true, true) == PluginStatus::NotInstalled);
    assert(decidePluginStatus(true, false, false, true, true) == PluginStatus::NoIdrive);
    // The plugin is mapped: all is well.
    assert(decidePluginStatus(true, true, true, false, false) == PluginStatus::Loaded);
    // Installed but not loaded: only a head unit that restarted since the
    // install and ran long enough reads as uncoded.
    assert(decidePluginStatus(true, true, false, true, true) == PluginStatus::NotCoded);
    assert(decidePluginStatus(true, true, false, false, true) == PluginStatus::PendingRestart);
    assert(decidePluginStatus(true, true, false, true, false) == PluginStatus::PendingRestart);
    assert(!strcmp(nbt::launcher::pluginStatusToken(PluginStatus::NotCoded), "not-coded"));
    assert(!strcmp(nbt::launcher::pluginStatusToken(PluginStatus::Loaded), "loaded"));
    // Off the car HmiMain3D is never found.
    assert(nbt::launcher::carPluginStatus("/nonexistent") == PluginStatus::NotInstalled);

    puts("hmi-restart tests: OK");
    return 0;
}
