// SPDX-License-Identifier: MPL-2.0
// Crash reports (nbt/log/crash_report.hpp): slots, numbering, listing, clearing,
// the run's output kept in memory, the endings that count as crashes, and
// the head unit's build their headers name (nbt/log/head_unit.hpp).
#include "nbt/fs.h"
#include "nbt/log/app_log.hpp"
#include "nbt/log/crash_report.hpp"
#include "nbt/log/head_unit.hpp"
#include "nbt/process.h"

#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        if (!(condition)) {                                                                        \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition);          \
            exit(1);                                                                               \
        }                                                                                          \
    } while (0)

static char root[256];

static void makeDir(const char *relative) {
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", root, relative);
    CHECK(mkdir(path, 0700) == 0);
}

static size_t slurp(const char *relative, char *out, size_t capacity) {
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", root, relative);
    FILE *f = fopen(path, "rb");
    CHECK(f);
    const size_t n = fread(out, 1, capacity - 1, f);
    CHECK(!ferror(f) && fclose(f) == 0);
    out[n] = 0;
    return n;
}

static bool exists(const char *relative) {
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", root, relative);
    return access(path, F_OK) == 0;
}

static int report(nbt_fs *fs, const char *app, const char *ending) {
    static const char output[] = "line one\nline two\n";
    const nbt::log::CrashFacts facts = {app, "1.2.3", 1002003, "by hand", 42, 1500, ending};
    const nbt::log::CrashSection section = {"Output", {output, NULL}, {sizeof(output) - 1, 0}};
    return nbt::log::writeCrashReport(fs, facts, &section, 1, NULL);
}

static void slotsAndNumbers(nbt_fs *fs) {
    nbt::log::CrashEntry entries[nbt::log::kCrashSlots];
    CHECK(nbt::log::listCrashReports(fs, "test", entries, nbt::log::kCrashSlots) == 0);
    char ending[32];
    for (unsigned i = 0; i < 7; ++i) {
        snprintf(ending, sizeof(ending), "ended by signal %u", i + 1);
        // Five slots: 0 to 4, then the oldest (report 1 in slot 0, report 2 in slot 1).
        CHECK(report(fs, "test", ending) == static_cast<int>(i < 5 ? i : i - 5));
    }
    CHECK(!exists("state/test/crash.next"));
    const int count = nbt::log::listCrashReports(fs, "test", entries, nbt::log::kCrashSlots);
    CHECK(count == 5);
    for (int i = 0; i < count; ++i) { // newest first: reports 7 to 3
        CHECK(entries[i].number == static_cast<unsigned long>(7 - i));
        CHECK(!strcmp(entries[i].app, "test") && !strcmp(entries[i].version, "1.2.3"));
        CHECK(strlen(entries[i].time) == 19);
        snprintf(ending, sizeof(ending), "ended by signal %d", 7 - i);
        CHECK(!strcmp(entries[i].ending, ending));
    }
    CHECK(entries[0].slot == 1 && entries[1].slot == 0 && entries[2].slot == 4);
    CHECK(nbt::log::listCrashReports(fs, "test", entries, 2) == 2 && entries[1].number == 6);

    char text[2048];
    slurp("state/test/crash.1", text, sizeof(text));
    const char *expected = "NBT Manager crash report\n"
                           "Application: test\n"
                           "Version: 1.2.3\n"
                           "Sequence: 1002003\n"
                           "Report: 7\n"
                           "Time: ";
    CHECK(!strncmp(text, expected, strlen(expected)));
    const char *rest = strstr(text, "\nStarted: ");
    const char *started = "\nStarted: by hand\nProcess: 42\nRan: 1.5 s\nEnded: ended by signal 7\n";
    CHECK(rest && !strncmp(rest, started, strlen(started)));
    rest += strlen(started);
    // The car's random id, the same in every report, then the sections.
    char car[64];
    slurp("state/manager/car-id", car, sizeof(car));
    CHECK(strlen(car) == 33 && car[32] == '\n' && strspn(car, "0123456789abcdef") == 32);
    CHECK(!strncmp(rest, "Car ID: ", 8) && !strncmp(rest + 8, car, 33));
    rest += 8 + 33;
    const char *sections = "\nOutput:\nline one\nline two\n\n";
    CHECK(!strncmp(rest, sections, strlen(sections)));
    char path[512];
    snprintf(path, sizeof(path), "%s/state/test/crash.1", root);
    struct stat st;
    CHECK(stat(path, &st) == 0 && (st.st_mode & 0777) == 0600);

    // Something else in a slot is not listed, and is the first to be replaced.
    FILE *stray = fopen(path, "w");
    CHECK(stray && fputs("not a report\n", stray) >= 0 && fclose(stray) == 0);
    CHECK(nbt::log::listCrashReports(fs, "test", entries, nbt::log::kCrashSlots) == 4);
    CHECK(report(fs, "test", "exited with status 139") == 1);
    CHECK(nbt::log::listCrashReports(fs, "test", entries, 1) == 1 && entries[0].number == 7 &&
          !strcmp(entries[0].ending, "exited with status 139"));

    // The manager's own reports live in state/manager.
    CHECK(report(fs, "manager", "manager GUI terminated by signal 11") == 0);
    CHECK(exists("state/manager/crash.0"));

    CHECK(nbt::log::clearCrashReports(fs, "test") == 0);
    CHECK(nbt::log::listCrashReports(fs, "test", entries, nbt::log::kCrashSlots) == 0);
    CHECK(nbt::log::listCrashReports(fs, "manager", entries, nbt::log::kCrashSlots) == 1);
    CHECK(report(fs, "test", "again") == 0);
    CHECK(nbt::log::listCrashReports(fs, "test", entries, 1) == 1 && entries[0].number == 1);
}

/* The car id is picked once and kept; a damaged one is replaced. */
static void carId(nbt_fs *fs) {
    char before[64], after[64], text[2048];
    slurp("state/manager/car-id", before, sizeof(before));
    CHECK(report(fs, "test", "ended by signal 11") >= 0);
    slurp("state/manager/car-id", after, sizeof(after));
    CHECK(!strcmp(before, after));
    char path[512];
    snprintf(path, sizeof(path), "%s/state/manager/car-id", root);
    FILE *bad = fopen(path, "w");
    CHECK(bad && fputs("not an id\n", bad) >= 0 && fclose(bad) == 0);
    const int slot = report(fs, "test", "ended by signal 11");
    CHECK(slot >= 0);
    slurp("state/manager/car-id", after, sizeof(after));
    CHECK(strlen(after) == 33 && strspn(after, "0123456789abcdef") == 32 && strcmp(before, after));
    snprintf(path, sizeof(path), "state/test/crash.%d", slot);
    slurp(path, text, sizeof(text));
    char line[sizeof(after) + sizeof("\nCar ID: ") - 1];
    snprintf(line, sizeof(line), "\nCar ID: %s", after);
    CHECK(strstr(text, line));
    CHECK(!exists("state/manager/car-id.next"));
    struct stat st;
    snprintf(path, sizeof(path), "%s/state/manager/car-id", root);
    CHECK(stat(path, &st) == 0 && (st.st_mode & 0077) == 0);
}

static void endings() {
    char text[128];
    const nbt::log::CrashEnding clean = {0, 0, 0}, failed = {3, 0, 0}, guest = {139, 0, 0},
                                hung = {124, 0, 0}, segv = {0, SIGSEGV, 0},
                                heartbeat = {0, 0, NBT_PROCESS_FAULT_HEARTBEAT};
    CHECK(!nbt::log::describeEnding(clean, text, sizeof(text)) &&
          !strcmp(text, "exited with status 0"));
    CHECK(!nbt::log::describeEnding(failed, text, sizeof(text)) &&
          !strcmp(text, "exited with status 3"));
    CHECK(nbt::log::describeEnding(guest, text, sizeof(text)));
    CHECK(nbt::log::describeEnding(hung, text, sizeof(text)));
    CHECK(nbt::log::describeEnding(segv, text, sizeof(text)) &&
          !strcmp(text, "ended by signal 11 (SIGSEGV, invalid memory access)"));
    CHECK(nbt::log::describeEnding(heartbeat, text, sizeof(text)) &&
          !strcmp(text, "stopped: no heartbeat ('R' on fd 3) for 3 s"));
    nbt::log::sequenceVersion(3001, text, sizeof(text));
    CHECK(!strcmp(text, "0.3.1"));
    nbt::log::sequenceVersion(1063003, text, sizeof(text));
    CHECK(!strcmp(text, "1.63.3"));
}

/* The run's newest bytes, kept even when the log file cannot be written. */
static void runTail() {
    nbt::log::AppLog log(NULL, "test");
    const char *first, *second;
    size_t firstSize, secondSize;
    log.beginRun();
    log.runTail(first, firstSize, second, secondSize);
    CHECK(firstSize == 0 && secondSize == 0);
    log.write("hello\n", 6);
    log.runTail(first, firstSize, second, secondSize);
    CHECK(firstSize == 6 && !memcmp(first, "hello\n", 6) && secondSize == 0);
    static char chunk[nbt::log::kRunTailMax - 8];
    memset(chunk, 'x', sizeof(chunk));
    log.write(chunk, sizeof(chunk));
    log.write("end\n", 4); // 2 bytes too many: "llo\n", the chunk, then "end\n"
    log.runTail(first, firstSize, second, secondSize);
    CHECK(firstSize + secondSize == nbt::log::kRunTailMax);
    static char whole[nbt::log::kRunTailMax];
    memcpy(whole, first, firstSize);
    memcpy(whole + firstSize, second, secondSize);
    CHECK(!memcmp(whole, "llo\nx", 5));
    CHECK(!memcmp(whole + sizeof(whole) - 5, "xend\n", 5));
    static char large[nbt::log::kRunTailMax + 10];
    memset(large, 'y', sizeof(large));
    large[sizeof(large) - 1] = 'z';
    log.write(large, sizeof(large));
    log.runTail(first, firstSize, second, secondSize);
    CHECK(firstSize == nbt::log::kRunTailMax && secondSize == 0 && first[firstSize - 1] == 'z');
    log.beginRun(); // a new run starts empty
    log.runTail(first, firstSize, second, secondSize);
    CHECK(firstSize == 0 && secondSize == 0);
}

static void writeFile(const char *relative, const char *text, size_t size) {
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", root, relative);
    FILE *f = fopen(path, "wb");
    CHECK(f && fwrite(text, 1, size, f) == size && fclose(f) == 0);
}

static void headUnit() {
    using namespace nbt::log;
    char path[300];
    snprintf(path, sizeof(path), "%s/car", root);
    CHECK(setenv("NBT_TEST_CAR_ROOT", path, 1) == 0);
    char build[kFirmwareMax + 1];
    CHECK(!firmwareVersion(build) && !build[0]); // no file
    WifiParts parts = wifiParts();
    CHECK(!parts.wifiDirect && !parts.carplay);
    char print[128];
    wifiFingerprint(print, sizeof(print));
    CHECK(!strcmp(print, "wifidir_app -, wpa_supplicant -, libwfdcfg -, mdnsd -"));
    const char *dirs[] = {"car",          "car/opt",         "car/opt/sys", "car/opt/sys/etc",
                          "car/opt/conn", "car/opt/conn/bin"};
    for (size_t i = 0; i < sizeof(dirs) / sizeof(dirs[0]); ++i) {
        makeDir(dirs[i]);
    }
    const char *const file = "car/opt/sys/etc/nbt_version.txt";
    static const struct {
        const char *text;
        const char *build; // NULL: refused
    } kCases[] = {{"NBTevo_Y21432J\r\n", "NBTevo_Y21432J"},
                  {"NBTevo_S19221I\n", "NBTevo_S19221I"},
                  {"NBT_I13072A", "NBT_I13072A"},
                  {"", NULL},
                  {"\n", NULL},
                  {"NBTevo Y21432J\n", NULL},
                  {"NBTevo_Y21432J\r", NULL},
                  {"NBTevo_Y21432J\nmore", "NBTevo_Y21432J"},
                  {"0123456789012345678901234567890123456789012345\n",
                   "0123456789012345678901234567890123456789012345"},
                  {"01234567890123456789012345678901234567890123456789\n", NULL}};
    for (size_t i = 0; i < sizeof(kCases) / sizeof(kCases[0]); ++i) {
        writeFile(file, kCases[i].text, strlen(kCases[i].text));
        const bool read = firmwareVersion(build);
        CHECK(read == (kCases[i].build != NULL));
        CHECK(!strcmp(build, kCases[i].build ? kCases[i].build : ""));
    }
    CHECK(firmwarePlatform("NBTevo_Y21432J") == Platform::Evo);
    CHECK(firmwarePlatform("NBT_I13072A") == Platform::OriginalNbt);
    CHECK(firmwarePlatform("NBTevo_") == Platform::Unknown);
    CHECK(firmwarePlatform("EntryNav2_X") == Platform::Unknown);
    writeFile("car/opt/conn/bin/wifidir_app", "abc", 3); // SHA-1 a9993e364706...
    parts = wifiParts();
    CHECK(parts.wifiDirect && !parts.carplay);
    wifiFingerprint(print, sizeof(print));
    CHECK(!strcmp(print, "wifidir_app a9993e364706, wpa_supplicant -, libwfdcfg -, mdnsd -"));
    CHECK(unsetenv("NBT_TEST_CAR_ROOT") == 0);
}

int main() {
    snprintf(root, sizeof(root), "/tmp/nbt-crash-report-test.%ld", static_cast<long>(getpid()));
    CHECK(mkdir(root, 0700) == 0);
    makeDir("state");
    makeDir("state/test");
    makeDir("state/manager");
    nbt_fs fs;
    char error[128];
    CHECK(nbt_fs_init(&fs, root, error, sizeof(error)) == 0);
    slotsAndNumbers(&fs);
    carId(&fs);
    endings();
    runTail();
    headUnit();
    char command[400];
    snprintf(command, sizeof(command), "rm -rf '%s'", root);
    CHECK(system(command) == 0);
    puts("crash report tests passed");
    return 0;
}
