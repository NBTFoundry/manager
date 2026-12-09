// SPDX-License-Identifier: MPL-2.0
/* spawn::detachStarted() as an application host start runs it, on the desktop
 * and in the QNX 6.5 VM (spawn() there): the child gets the start pipe as
 * descriptor 3, the start waits until the child closes it, not until the child
 * ends, and gives up after its time. Usage: spawn-started-probe <its own
 * absolute path>; prints "spawn started: OK". */
#include "nbt/process/spawn.hpp"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

namespace {

void sleepMs(unsigned ms) {
    struct timespec delay = {static_cast<time_t>(ms / 1000),
                             static_cast<long>(ms % 1000) * 1000000L};
    while (nanosleep(&delay, &delay) != 0) {
    }
}

/* The child: says it started after `closeMs`, ends `endMs` later. */
int child(int argc, char **argv) {
    if (argc != 6 || strcmp(argv[4], "--started-fd") || strcmp(argv[5], "3") ||
        fcntl(nbt::process::spawn::kStartedFd, F_GETFD) < 0) {
        return 3;
    }
    if (!strcmp(argv[2], "fail")) {
        return 4; // ends without saying so
    }
    nbt::process::spawn::setStarted(nbt::process::spawn::kStartedFd);
    sleepMs(static_cast<unsigned>(atoi(argv[2])));
    nbt::process::spawn::started();
    sleepMs(static_cast<unsigned>(atoi(argv[3])));
    return 0;
}

/* Starts the child; true when the wait took [low, high) ms. */
bool start(char *self, const char *closeMs, const char *endMs, unsigned timeoutMs, unsigned low,
           unsigned high) {
    nbt::process::spawn::ChildPlan plan;
    plan.executable = self;
    plan.arguments[0] = self;
    plan.arguments[1] = const_cast<char *>("child");
    plan.arguments[2] = const_cast<char *>(closeMs);
    plan.arguments[3] = const_cast<char *>(endMs);
    plan.arguments[4] = NULL;
    unsigned waited = 0;
    const nbt::core::Status status = nbt::process::spawn::detachStarted(&plan, timeoutMs, &waited);
    const bool within = status.ok() && waited >= low && waited < high;
    printf("spawn started: closes at %s ms, ends %s ms later, waits at most %u: %u ms (%s)\n",
           closeMs, endMs, timeoutMs, waited,
           !status.ok() ? status.message()
           : within     ? "as expected"
                        : "WRONG");
    return within;
}

} // namespace

int main(int argc, char **argv) {
    if (argc > 1 && !strcmp(argv[1], "child")) {
        return child(argc, argv);
    }
    if (argc != 2 || argv[1][0] != '/') {
        fprintf(stderr, "usage: spawn-started-probe <its own absolute path>\n");
        return 2;
    }
    // Bounds leave room for a slow start under QEMU. Says so at 300 ms and
    // lives on 2.5 s: the start returns at 300 ms, not when the child ends.
    // Says so only at 3 s: the start gives up at 400 ms. Ends without saying
    // so: the start returns then, not after its 3 s.
    const bool ok = start(argv[1], "300", "2500", 3000, 250, 1700) &&
                    start(argv[1], "3000", "0", 400, 400, 2000) &&
                    start(argv[1], "fail", "0", 3000, 0, 2500);
    printf("spawn started: %s\n", ok ? "OK" : "FAIL");
    return ok ? 0 : 1;
}
