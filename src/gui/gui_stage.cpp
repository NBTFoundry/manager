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

static const size_t kStageLineMax = kGuiStageMax + 24; // the PID, a space, a newline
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

bool plain(char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' ||
           c == '.' || c == '-';
}

// Words of [A-Za-z0-9_.()-] with one space between two ("closing.done
// (run.frame)"), as the phone's scrub keeps a stage line.
bool validStage(const char *stage, size_t length) {
    if (!stage || !length || length > kGuiStageMax || stage[0] == ' ' || stage[length - 1] == ' ') {
        return false;
    }
    size_t word = 0;
    for (size_t i = 0; i < length; ++i) {
        const char c = stage[i];
        if (c == ' ' && word) {
            word = 0;
        } else if ((!plain(c) && c != '(' && c != ')') || ++word > kGuiStageWord) {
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

void guiStageWord(const char *text, char out[kGuiStageWord + 1]) {
    char whole[160];
    size_t length = 0, last = 0; // where the last word starts
    for (; *text && length + 1 < sizeof(whole); ++text) {
        if (plain(*text)) {
            last = length && whole[length - 1] == '-' ? length : last;
            whole[length++] = *text;
        } else if (length && whole[length - 1] != '-') {
            whole[length++] = '-';
        }
    }
    length -= length && whole[length - 1] == '-' ? 1 : 0;
    size_t tail = length > kGuiStageWord ? length - last : 0;
    tail = tail < kGuiStageWord ? tail : 0;
    const size_t head = length > kGuiStageWord ? kGuiStageWord - tail : length;
    memcpy(out, whole, head);
    memcpy(out + head, whole + length - tail, tail);
    if (tail) {
        out[head - 1] = '-';
    }
    out[head + tail] = 0;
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
