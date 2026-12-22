// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/gui_stage.hpp"

#include "nbt/gui/hmi_hold.hpp"

#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

namespace nbt {
namespace gui {
namespace {

static const size_t kStageMax = 32;
static const size_t kStageLineMax = 64;
const char *volatile currentStep = "start";
const char *volatile stoppedStep = NULL;

bool stagePath(const char *root, char *out, size_t size) {
#ifdef NBT_TESTING
    if (!root || !root[0]) {
        return false;
    }
    const int n = snprintf(out, size, "%s/gui-stage", root);
    return n > 0 && static_cast<size_t>(n) < size;
#else
    (void)root;
    const int n = snprintf(out, size, "/dev/shmem/nbt-manager-gui-stage");
    return n > 0 && static_cast<size_t>(n) < size;
#endif
}

// Words of [A-Za-z0-9_.()-] with one space between two ("closing.done
// (run.frame)"), as the phone's scrub keeps a stage line.
bool validStage(const char *stage, size_t length) {
    if (!stage || !length || length > kStageMax || stage[0] == ' ' || stage[length - 1] == ' ') {
        return false;
    }
    for (size_t i = 0; i < length; ++i) {
        const char c = stage[i];
        const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                        (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '(' || c == ')' ||
                        c == '-' || (c == ' ' && stage[i - 1] != ' ');
        if (!ok) {
            return false;
        }
    }
    return true;
}

bool parsePid(const char *text, size_t size, size_t &offset, uint64_t &value) {
    size_t digits = 0;
    value = 0;
    while (offset < size && text[offset] >= '0' && text[offset] <= '9') {
        const unsigned digit = static_cast<unsigned>(text[offset] - '0');
        if (digits >= 20 || value > (UINT64_MAX - digit) / 10u) {
            return false;
        }
        value = value * 10u + digit;
        ++offset;
        ++digits;
    }
    if (!digits || (digits > 1 && text[offset - digits] == '0')) {
        return false;
    }
    return value > 0 && value <= INT_MAX;
}

} // namespace

void guiStep(const char *step) {
    currentStep = step;
}

void guiStopped() {
    if (!stoppedStep) {
        stoppedStep = currentStep;
    }
}

const char *guiStoppedIn() {
    return stoppedStep;
}

void guiStageWrite(const char *root, pid_t pid, const char *stage) {
    if (pid <= 0 || !stage) {
        return;
    }
    const size_t length = strlen(stage);
    char path[PATH_MAX];
    char line[kStageLineMax];
    if (!validStage(stage, length) || !stagePath(root, path, sizeof(path))) {
        return;
    }
    const int n = snprintf(line, sizeof(line), "%ld %s\n", static_cast<long>(pid), stage);
    if (n > 0 && static_cast<size_t>(n) < sizeof(line)) {
        (void)shmemWriteLine(path, line, static_cast<size_t>(n));
    }
}

bool guiStageRead(const char *root, pid_t pid, char *out, size_t size) {
    if (out && size) {
        out[0] = 0;
    }
    if (!out || size < 2) {
        return false;
    }
    char path[PATH_MAX];
    if (!stagePath(root, path, sizeof(path))) {
        return false;
    }
    char text[kStageLineMax + 1];
    const int count = shmemReadLine(path, text, sizeof(text));
    if (count <= 0 || static_cast<size_t>(count) > kStageLineMax) {
        return false;
    }
    const size_t total = static_cast<size_t>(count);
    size_t offset = 0;
    uint64_t parsedPid = 0;
    if (!parsePid(text, total, offset, parsedPid) || offset >= total || text[offset++] != ' ') {
        return false;
    }
    if (pid > 0 && static_cast<pid_t>(parsedPid) != pid) {
        return false;
    }
    const size_t start = offset;
    while (offset < total && text[offset] != '\n') {
        ++offset;
    }
    const size_t stageLen = offset - start;
    if (offset + 1 != total || text[offset] != '\n' || !validStage(text + start, stageLen) ||
        stageLen >= size) {
        return false;
    }
    memcpy(out, text + start, stageLen);
    out[stageLen] = 0;
    return true;
}

} // namespace gui
} // namespace nbt
