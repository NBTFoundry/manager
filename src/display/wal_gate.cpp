// SPDX-License-Identifier: MPL-2.0
/* manager/display, the original NBT's car-screen gate (nbt/display/wal.hpp): read by the GUI
 * before it opens its window, written around that opening and by the display deadline, and by
 * the launcher's --display-enable/--display-disable/--display-retry for the owner. */
#include "nbt/display/wal.hpp"

#if NBT_WAL_DISPLAY

#include "nbt/log.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

namespace nbt {
namespace display {
namespace {

const char *gateRoot = NULL;
const char *gateVersion = NULL;
// The start before ended while opening its window, or failed there (kOnce, and why): this one is
// the second.
const char kOpening[] = "opening", kAgain[] = "opening again", kOnce[] = "failed once: ";
bool second = false;

/* The word at `text` up to a space or the end, into `out`; what follows it. */
const char *word(const char *text, char *out, size_t size) {
    size_t n = 0;
    while (*text == ' ') {
        ++text;
    }
    while (*text && *text != ' ') {
        if (n + 1 < size) {
            out[n++] = *text;
        }
        ++text;
    }
    out[n] = 0;
    return *text == ' ' ? text + 1 : text;
}

bool openFs(nbt_fs &fs) {
    return gateRoot && !nbt_fs_init(&fs, gateRoot, NULL, 0);
}

} // namespace

Gate readGate(nbt_fs *fs) {
    Gate gate;
    memset(&gate, 0, sizeof(gate));
    gate.state = kGateOn;
    const int fd = fs ? nbt_fs_open(fs, NBT_FS_MANAGER_DISPLAY, "manager", NULL, NBT_FS_READ) : -1;
    if (fd < 0) {
        return gate;
    }
    char text[256];
    ssize_t n;
    do {
        n = read(fd, text, sizeof(text) - 1);
    } while (n < 0 && errno == EINTR);
    close(fd);
    text[n > 0 ? n : 0] = 0;
    text[strcspn(text, "\r\n")] = 0;
    char state[16];
    const char *rest = word(text, state, sizeof(state));
    if (!strcmp(state, "off")) {
        gate.state = kGateOff;
        return gate;
    }
    const bool trying = !strcmp(state, "trying"), failed = !strcmp(state, "failed");
    if (trying || failed) {
        gate.state = trying ? kGateTrying : kGateFailed;
        rest = word(rest, gate.version, sizeof(gate.version));
        snprintf(gate.reason, sizeof(gate.reason), "%s", rest);
    }
    return gate;
}

int writeGate(nbt_fs *fs, GateState state, const char *version, const char *reason) {
    if (state == kGateOn) {
        return clearGate(fs);
    }
    char text[256];
    const char *name = state == kGateOff ? "off" : state == kGateTrying ? "trying" : "failed";
    int n = state == kGateOff
                ? snprintf(text, sizeof(text), "off\n")
                : snprintf(text, sizeof(text), "%s %s %s\n", name,
                           version && *version ? version : "dev", reason && *reason ? reason : "-");
    if (n <= 0 || n >= static_cast<int>(sizeof(text))) {
        n = static_cast<int>(sizeof(text)) - 1;
        text[n - 1] = '\n';
    }
    // One line: no newline from a reason inside it.
    for (int i = 0; i < n - 1; ++i) {
        text[i] = text[i] == '\n' || text[i] == '\r' ? ' ' : text[i];
    }
    return nbt_fs_replace_text(fs, NBT_FS_MANAGER_DISPLAY_NEXT, NBT_FS_MANAGER_DISPLAY, "manager",
                               text, static_cast<size_t>(n));
}

int clearGate(nbt_fs *fs) {
    if (nbt_fs_unlink(fs, NBT_FS_MANAGER_DISPLAY, "manager", NULL) && errno != ENOENT) {
        return -1;
    }
    return 0;
}

void gateStart(const char *root, const char *version) {
    gateRoot = root;
    gateVersion = version;
}

bool gateAllows(char *why, size_t size) {
    nbt_fs fs;
    if (!openFs(fs)) {
        return true;
    }
    Gate gate = readGate(&fs);
    const bool mine = gateVersion && !strcmp(gate.version, gateVersion);
    // Ended from outside once says little: a slow start (installer #4, "not ready within 5 s"), the
    // power gone. Twice in a row, it is the display's libraries.
    second = gate.state == kGateTrying && mine;
    if (second && !strcmp(gate.reason, kAgain)) {
        snprintf(gate.reason, sizeof(gate.reason), "the last start ended while opening it");
        (void)writeGate(&fs, kGateFailed, gateVersion, gate.reason);
        gate.state = kGateFailed;
    }
    if (gate.state == kGateOff) {
        snprintf(why, size, "turned off (launcher --display-enable turns it on)");
        return false;
    }
    if (gate.state == kGateFailed && mine) {
        snprintf(why, size, "failed in this version: %s", gate.reason);
        return false;
    }
    return true;
}

void gateTrying() {
    nbt_fs fs;
    if (openFs(fs) && writeGate(&fs, kGateTrying, gateVersion, second ? kAgain : kOpening) != 0) {
        nbt_logf("display: manager/display not written (errno %d)", errno);
    }
}

void gateShown() {
    nbt_fs fs;
    if (openFs(fs) && readGate(&fs).state == kGateTrying) {
        (void)clearGate(&fs);
    }
}

void gateFailed(const char *reason) {
    nbt_fs fs;
    char once[160];
    snprintf(once, sizeof(once), "%s%s", kOnce, reason);
    // A driver that refused or hung once may work at the next start (a slow disk, a video just
    // ended); twice in a row, this version leaves the display alone.
    if (openFs(fs) && writeGate(&fs, second ? kGateFailed : kGateTrying, gateVersion,
                                second ? reason : once) != 0) {
        nbt_logf("display: the failure not recorded (errno %d)", errno);
    }
}

} // namespace display
} // namespace nbt

#endif // NBT_WAL_DISPLAY
