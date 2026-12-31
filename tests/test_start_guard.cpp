// SPDX-License-Identifier: MPL-2.0
/* The NBT EVO plugin's guard over iDrive's starts (nbt/storage/start_guard.hpp) and the
 * launcher that watches one (nbt/launcher/idrive_watch.hpp), over whole rows of starts. */
#include "nbt/launcher/idrive_watch.hpp"
#include "nbt/launcher/plugin_status.hpp"
#include "nbt/storage/start_guard.hpp"

#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <sys/resource.h>
#include <unistd.h>

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        if (!(condition)) {                                                                        \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition);          \
            exit(1);                                                                               \
        }                                                                                          \
    } while (0)

using namespace nbt::storage;
using namespace nbt::launcher;

namespace {

char folder[] = "/tmp/nbt-start-guard-XXXXXX", beatFile[sizeof(folder) + 8];

std::string at(const char *name) {
    return std::string(folder) + "/" + name;
}
bool there(const char *name) {
    return !access(at(name).c_str(), F_OK);
}
void put(const char *name, const char *text) {
    FILE *f = fopen(at(name).c_str(), "w");
    CHECK(f && fputs(text, f) >= 0 && !fclose(f));
}

void fullDisk(bool full) {
    struct rlimit limit;
    CHECK(!getrlimit(RLIMIT_FSIZE, &limit));
    limit.rlim_cur = full ? 0 : limit.rlim_max;
    CHECK(signal(SIGXFSZ, SIG_IGN) != SIG_ERR && !setrlimit(RLIMIT_FSIZE, &limit));
}

enum How { Proven, Cut, Crash };

/* One start of the unit and how it ended; whether the plugin worked in it. */
bool start(How how) {
    StartRecord record;
    const bool allowed = guardBegin(folder, 42, record);
    CHECK(!there("idrive-crashed")); // spent
    if (allowed && how == Proven) {
        guardClear(folder);
    } else if (allowed && how == Crash) {
        CHECK(guardNoteCrash(folder, record.start));
    }
    return allowed;
}

void testCrashes() {
    guardClear(folder);
    CHECK(start(Crash) && start(Crash));
    CHECK(!start(Cut));  // without the plugin
    CHECK(start(Crash)); // one more try
    for (int i = 0; i < 50; ++i) {
        CHECK(!start(i % 2 ? Cut : Proven)); // off for good
    }
    guardClear(folder); // the manager installed again
    CHECK(start(Crash) && start(Crash) && !start(Cut) && start(Proven));   // the try went well
    CHECK(start(Crash) && start(Proven) && start(Crash) && start(Proven)); // never in a row
    CHECK(start(Crash) && start(Cut) && start(Crash) && !start(Cut));
    CHECK(start(Cut) && start(Cut) && start(Crash) && !start(Cut)); // short trips decide nothing
    guardClear(folder);
}

void testShortTrips() {
    guardClear(folder);
    // Nine in a row, then a real one, again and again.
    for (int round = 0; round < 20; ++round) {
        for (int i = 0; i < 9; ++i) {
            CHECK(start(Cut));
        }
        CHECK(start(Proven));
    }
    // Never a real one: one start in eleven goes without, and it never ends the plugin.
    int without = 0;
    for (int i = 0; i < 110; ++i) {
        without += !start(Cut);
    }
    CHECK(without == 10);
    guardClear(folder);
}

void testFiles() {
    StartRecord record;
    guardClear(folder);
    CHECK(!guardRead(folder, record));
    // A note counts only for the start it names.
    CHECK(guardBegin(folder, 7, record) && record.start == 1 && record.idrive == 7);
    CHECK(guardNoteCrash(folder, 9));
    CHECK(guardBegin(folder, 7, record) && record.crashes == 0 && record.start == 2);
    // Damaged records are none.
    const char *const bad[] = {"", "v1", "v2 0 0 0 1 7\n", "v1 9 0 0 1 7\n", "v1 0 99 0 1 7\n"};
    for (unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        put("idrive-start", bad[i]);
        CHECK(!guardRead(folder, record));
        CHECK(guardBegin(folder, 7, record) && record.start == 1);
    }
    // A link in their place is not followed.
    guardClear(folder);
    put("other", "mine");
    CHECK(!symlink(at("other").c_str(), at("idrive-start.next").c_str()));
    CHECK(guardBegin(folder, 7, record));
    char text[8] = {};
    const int fd = open(at("other").c_str(), O_RDONLY);
    CHECK(fd >= 0 && read(fd, text, 7) == 4 && !strcmp(text, "mine") && !close(fd));
    // Gone for good, also when the unit stops before the removal reaches the disk: what a
    // removed file held no longer counts.
    CHECK(guardNoteCrash(folder, record.start));
    CHECK(!link(at("idrive-start").c_str(), at("start.kept").c_str()));
    CHECK(!link(at("idrive-crashed").c_str(), at("crashed.kept").c_str()));
    guardClear(folder);
    CHECK(!there("idrive-start") && !there("idrive-crashed"));
    CHECK(!rename(at("start.kept").c_str(), at("idrive-start").c_str()));
    CHECK(!guardRead(folder, record));
    guardClear(folder);
    CHECK(guardBegin(folder, 7, record) && record.start == 1);
    CHECK(!rename(at("crashed.kept").c_str(), at("idrive-crashed").c_str()));
    CHECK(guardBegin(folder, 7, record) && record.crashes == 0);
    // A full disk as the plugin is left out: for that start alone, not for every one after it
    // (0.58.0 to 0.60.5). A plugin found guilty twice stays out.
    guardClear(folder);
    CHECK(start(Crash) && start(Crash));
    fullDisk(true);
    CHECK(!guardBegin(folder, 42, record) && !there("idrive-start"));
    CHECK(guardBegin(folder, 42, record) && guardBegin(folder, 42, record));
    fullDisk(false);
    guardClear(folder);
    CHECK(start(Crash) && start(Crash) && !start(Cut) && start(Crash) && !start(Cut));
    fullDisk(true);
    CHECK(!guardBegin(folder, 42, record) && !guardBegin(folder, 42, record));
    fullDisk(false);
    guardClear(folder);
    // No folder: the plugin works.
    CHECK(guardBegin("/nonexistent", 7, record));
    // The capture shim's file goes only with a start without the plugin.
    guardClear(folder);
    put("hmi.env", "LD_PRELOAD=x\n");
    CHECK(start(Crash) && start(Crash) && there("hmi.env"));
    CHECK(!start(Cut) && !there("hmi.env"));
    guardClear(folder);
}

void testStatus() {
    const char *const f = folder;
    guardClear(f);
    CHECK(guardedPluginStatus(PluginStatus::Loaded, f) == PluginStatus::Loaded);
    CHECK(start(Crash) && start(Crash));
    CHECK(guardedPluginStatus(PluginStatus::Loaded, f) == PluginStatus::Loaded);
    CHECK(!start(Cut));
    CHECK(guardedPluginStatus(PluginStatus::Loaded, f) == PluginStatus::Paused);
    CHECK(guardedPluginStatus(PluginStatus::NotCoded, f) == PluginStatus::NotCoded);
    CHECK(start(Crash) && !start(Cut));
    CHECK(guardedPluginStatus(PluginStatus::Loaded, f) == PluginStatus::Off);
    CHECK(!strcmp(pluginStatusToken(PluginStatus::Paused), "paused-after-crashes"));
    CHECK(!strcmp(pluginStatusToken(PluginStatus::Off), "off-after-crashes"));
    guardClear(f);
}

/* iDrive under the watcher: it dies, hangs and polls at the times given (0: never). */
struct Drive {
    uint64_t now, diesAt, hangsAt, wakesAt, provenAt;
};
bool alive(void *ctx, pid_t pid) {
    const Drive &d = *static_cast<Drive *>(ctx);
    CHECK(pid == 42);
    return !d.diesAt || d.now < d.diesAt;
}
uint64_t nowMs(void *ctx) {
    return static_cast<Drive *>(ctx)->now;
}
void sleepMs(void *ctx, unsigned ms) {
    Drive &d = *static_cast<Drive *>(ctx);
    d.now += ms;
    const bool hangs = d.hangsAt && d.now >= d.hangsAt && (!d.wakesAt || d.now < d.wakesAt);
    if (alive(ctx, 42) && !hangs) {
        guardBeat(beatFile, d.now);
    }
    if (d.provenAt && d.now >= d.provenAt) {
        guardClear(folder);
    }
}
/* How long the watcher ran. */
uint64_t watch(Drive d) {
    StartRecord record;
    guardClear(folder);
    (void)unlink(beatFile);
    CHECK(guardBegin(folder, 42, record));
    const uint64_t from = d.now;
    const WatchOps ops = {&alive, &nowMs, &sleepMs, &d};
    CHECK(!watchIdrive(folder, beatFile, ops));
    return d.now - from;
}

void testWatcher() {
    const Drive proven = {5000, 0, 0, 0, 125000};
    CHECK(watch(proven) == 120000 && !there("idrive-crashed") && !there("idrive-start"));
    // Crashed: on the disk well within the 10 s iDrive's watchdog takes.
    const Drive dies = {5000, 25000, 0, 0, 0};
    CHECK(watch(dies) <= 24000 && there("idrive-crashed"));
    CHECK(start(Crash) && !start(Cut)); // it counted: this is the second
    const Drive diesAtOnce = {5000, 5000, 0, 0, 0};
    CHECK(watch(diesAtOnce) <= 4000 && there("idrive-crashed"));
    // Hangs: noted too, and taken back when iDrive goes on.
    const Drive hangs = {5000, 0, 25000, 0, 0};
    CHECK(watch(hangs) <= 130000 && there("idrive-crashed"));
    const Drive slow = {5000, 0, 25000, 33000, 125000};
    CHECK(watch(slow) == 120000 && !there("idrive-crashed"));
    // Busy for four seconds: nothing.
    const Drive busy = {5000, 0, 25000, 29000, 0};
    (void)watch(busy);
    CHECK(!there("idrive-crashed"));
    // A start without the plugin is not watched.
    StartRecord record;
    guardClear(folder);
    CHECK(start(Crash) && start(Crash) && !guardBegin(folder, 42, record));
    Drive d = {5000, 5000, 0, 0, 0};
    const WatchOps ops = {&alive, &nowMs, &sleepMs, &d};
    CHECK(!watchIdrive(folder, beatFile, ops) && d.now == 5000);
    guardClear(folder);
}

} // namespace

int main() {
    CHECK(mkdtemp(folder));
    snprintf(beatFile, sizeof(beatFile), "%s/beat", folder);
    testCrashes();
    testShortTrips();
    testFiles();
    testStatus();
    testWatcher();
    const std::string clean = std::string("rm -rf '") + folder + "'";
    CHECK(!system(clean.c_str()));
    puts("start guard tests passed");
    return 0;
}
