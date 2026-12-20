// SPDX-License-Identifier: MPL-2.0
/* The launcher's car-screen switches (nbt/launcher/display_gate.hpp). */
#include "nbt/launcher/display_gate.hpp"

#include "nbt/display/wal.hpp"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

namespace nbt {
namespace launcher {

#if NBT_WAL_DISPLAY

bool isDisplayVerb(const char *verb) {
    return verb && (!strcmp(verb, "--display-status") || !strcmp(verb, "--display-enable") ||
                    !strcmp(verb, "--display-disable") || !strcmp(verb, "--display-retry"));
}

int displayVerb(const char *verb, const char *root, FILE *out) {
    if (!isDisplayVerb(verb)) {
        return 2;
    }
#ifdef NBT_TESTING
    root = getenv("NBT_TEST_MANAGER_ROOT") ? getenv("NBT_TEST_MANAGER_ROOT") : root;
#endif
    nbt_fs fs;
    if (!root || nbt_fs_init(&fs, root, NULL, 0)) {
        fprintf(out, "DISPLAY error %d\n", errno);
        return 1;
    }
    display::Gate gate = display::readGate(&fs);
    int failed = 0;
    if (!strcmp(verb, "--display-enable")) {
        failed = display::clearGate(&fs);
    } else if (!strcmp(verb, "--display-disable")) {
        failed = display::writeGate(&fs, display::kGateOff, NULL, NULL);
    } else if (!strcmp(verb, "--display-retry") && gate.state != display::kGateOff &&
               gate.state != display::kGateOn) {
        failed = display::clearGate(&fs);
    }
    if (failed) {
        fprintf(out, "DISPLAY error %d\n", errno);
        return 1;
    }
    gate = display::readGate(&fs);
    switch (gate.state) {
    case display::kGateOff:
        fprintf(out, "DISPLAY off\n");
        break;
    case display::kGateTrying:
        fprintf(out, "DISPLAY trying %s\n", gate.version);
        break;
    case display::kGateFailed:
        fprintf(out, "DISPLAY failed %s: %s\n", gate.version, gate.reason);
        break;
    default:
        fprintf(out, "DISPLAY on\n");
        break;
    }
    return 0;
}

#else

bool isDisplayVerb(const char *) {
    return false;
}

int displayVerb(const char *, const char *, FILE *) {
    return 2;
}

#endif

} // namespace launcher
} // namespace nbt
