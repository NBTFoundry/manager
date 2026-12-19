// SPDX-License-Identifier: MPL-2.0
#include "nbt/model/main_menu.hpp"

#include <stdio.h>
#include <string.h>

namespace nbt {
namespace model {
namespace {

struct Edit {
    const char *from;
    const char *to;
};

// In NbtManager.xml order: App Manager's pluginApp, its model 40, App shortcut 1.
const Edit kEdits[] = {
    {"insertAfterFocusID=\"2270\" insertStateID=\"20\" text=\"App Manager\">",
     "insertAfterFocusID=\"1058\" insertStateID=\"1\" text=\"App Manager\">"},
    {"<raIntModel id=\"40\" modelType=\"NativeStateID\" value=\"20\"/>",
     "<raIntModel id=\"40\" modelType=\"NativeStateID\" value=\"1\"/>"},
    {"insertAfterFocusID=\"32755\" insertStateID=\"20\" text=\"App shortcut 1\">",
     "insertAfterFocusID=\"2270\" insertStateID=\"20\" text=\"App shortcut 1\">"},
};
const size_t kEditCount = sizeof(kEdits) / sizeof(kEdits[0]);

/* Where `needle` starts in `text` at or after `from`, or `length`. */
size_t find(const char *text, size_t length, size_t from, const char *needle) {
    const size_t n = strlen(needle);
    for (size_t i = from; n <= length && i + n <= length; ++i) {
        if (!memcmp(text + i, needle, n)) {
            return i;
        }
    }
    return length;
}

} // namespace

size_t pluginXmlMainMenu(const char *xml, size_t length, char *out, size_t size) {
    if (!xml || !out) {
        return 0;
    }
    size_t at[kEditCount];
    for (size_t e = 0; e < kEditCount; ++e) {
        at[e] = find(xml, length, 0, kEdits[e].from);
        if (at[e] == length || find(xml, length, at[e] + 1, kEdits[e].from) != length ||
            (e && at[e] < at[e - 1] + strlen(kEdits[e - 1].from))) {
            return 0; // missing, twice, or out of the file's order
        }
    }
    size_t used = 0, read = 0;
    for (size_t e = 0; e <= kEditCount; ++e) {
        const size_t end = e < kEditCount ? at[e] : length;
        const size_t keep = end - read;
        const size_t put = e < kEditCount ? strlen(kEdits[e].to) : 0;
        if (keep + put > size - used) {
            return 0;
        }
        memcpy(out + used, xml + read, keep);
        used += keep;
        if (e < kEditCount) {
            memcpy(out + used, kEdits[e].to, put);
            used += put;
            read = end + strlen(kEdits[e].from);
        }
    }
    return used;
}

bool mainMenuGuardStart(MainMenuGuard &record) {
    record.stops = record.open ? record.stops + 1 : 0;
    if (record.stops >= kMainMenuGuardStops) {
        record.stops = 0;
        record.open = false;
        return false;
    }
    record.open = true;
    return true;
}

void mainMenuGuardSurvived(MainMenuGuard &record) {
    record.stops = 0;
    record.open = false;
}

bool mainMenuGuardParse(const char *text, size_t length, MainMenuGuard &record) {
    char copy[32];
    unsigned stops = 0, open = 0;
    char end = 0;
    if (!text || !length || length >= sizeof(copy) ||
        memchr(text, '\n', length) != text + length - 1) {
        return false; // one line, ended
    }
    memcpy(copy, text, length);
    copy[length] = 0;
    if (sscanf(copy, "%u %u%c", &stops, &open, &end) != 3 || end != '\n' || open > 1 ||
        stops > kMainMenuGuardStops) {
        return false;
    }
    record.stops = stops;
    record.open = open != 0;
    return true;
}

size_t mainMenuGuardFormat(const MainMenuGuard &record, char *out, size_t size) {
    const int n = snprintf(out, size, "%u %u\n", record.stops, record.open ? 1u : 0u);
    return n > 0 && static_cast<size_t>(n) < size ? static_cast<size_t>(n) : 0;
}

} // namespace model
} // namespace nbt
