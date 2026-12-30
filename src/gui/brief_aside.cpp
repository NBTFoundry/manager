// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/brief_aside.hpp"

#include <stdio.h>
#include <string.h>

namespace nbt {
namespace gui {
namespace {

const size_t kKeepMax = 48;

bool sequenceOf(const char *text, size_t size, size_t &offset, uint64_t &value) {
    value = 0;
    const size_t start = offset;
    while (offset < size && text[offset] >= '0' && text[offset] <= '9' && offset - start < 20) {
        const uint64_t digit = static_cast<uint64_t>(text[offset] - '0');
        if (value > (UINT64_MAX - digit) / 10u) {
            return false;
        }
        value = value * 10u + digit;
        ++offset;
    }
    return offset > start && (offset - start == 1 || text[start] != '0');
}

} // namespace

bool briefContext(int context) {
    for (size_t i = 0; i < sizeof(kBriefContexts) / sizeof(kBriefContexts[0]); ++i) {
        if (kBriefContexts[i] == context) {
            return true;
        }
    }
    return false;
}

BriefHint briefHint(int context, bool contextSafe, bool carNeedsScreen, uint64_t keyMs,
                    uint64_t lostMs) {
    if (carNeedsScreen) {
        return BriefCar;
    }
    if (keyMs && lostMs && keyMs + kBriefKeyMs >= lostMs) {
        return BriefDriver;
    }
    return lostMs && contextSafe && context >= 0 && briefContext(context) ? BriefShort : BriefOther;
}

int holdKeepPath(const char *signalPath, char *out, size_t size) {
    if (!signalPath || !out || !size) {
        return -1;
    }
    const int n = snprintf(out, size, "%s-keep", signalPath);
    return n < 0 || static_cast<size_t>(n) >= size ? -1 : 0;
}

int holdKeepWrite(const char *path, uint64_t sequence, HoldKeep keep) {
    if (!path || (keep != KeepAside && keep != KeepResume)) {
        return -1;
    }
    char text[kKeepMax];
    const int n =
        snprintf(text, sizeof(text), "%llu %s\n", static_cast<unsigned long long>(sequence),
                 keep == KeepAside ? "keep" : "resume");
    if (n < 0 || static_cast<size_t>(n) >= sizeof(text)) {
        return -1;
    }
    return shmemWriteLine(path, text, static_cast<size_t>(n));
}

HoldKeep holdKeepParse(const char *text, size_t size, uint64_t sequence) {
    if (!text || !size || size > kKeepMax) {
        return KeepNone;
    }
    size_t offset = 0;
    uint64_t value = 0;
    if (!sequenceOf(text, size, offset, value) || value != sequence || offset >= size ||
        text[offset++] != ' ') {
        return KeepNone;
    }
    if (size - offset == 5 && !memcmp(text + offset, "keep\n", 5)) {
        return KeepAside;
    }
    if (size - offset == 7 && !memcmp(text + offset, "resume\n", 7)) {
        return KeepResume;
    }
    return KeepNone;
}

HoldKeep holdKeepRead(const char *path, uint64_t sequence) {
    char text[kKeepMax + 1];
    const int n = path ? shmemReadLine(path, text, sizeof(text)) : -1;
    return n > 0 ? holdKeepParse(text, static_cast<size_t>(n), sequence) : KeepNone;
}

AsideStep asideStep(HoldSignal signal, HoldKeep keep, bool installing, bool appShown, bool kept) {
    switch (signal) {
    case SignalShow:
        if (keep == KeepResume) {
            return kept && !installing ? StepResume : StepNothing;
        }
        return StepShow;
    case SignalPause:
        return StepPause;
    case SignalAside:
        if (installing) {
            return StepHide; // as before: hidden, the worker running
        }
        return keep == KeepAside && appShown ? StepKeep : StepClose;
    default:
        return StepNothing;
    }
}

} // namespace gui
} // namespace nbt
