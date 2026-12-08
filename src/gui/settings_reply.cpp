// SPDX-License-Identifier: MPL-2.0
/* SETTINGS: an application's settings and what its settings page offers
 * (PROTOCOL.md "Application settings"). */
#include "nbt/gui/reply_parser.hpp"

#include "nbt/manager_settings.h"
#include "nbt/settings.h"
#include "nbt/util.h"

#include <stdio.h>
#include <string.h>

namespace nbt {
namespace gui {

int ReplyParser::parseSettings(UiController &ui, const char *reply) {
    char copy[kReplyMax], *f[NBT_SETTINGS_MAX + 3], number[3];
    const char *end = NULL;
    nbt_settings parsed;
    uint64_t count = 0;
    if (strncmp(reply, "SETTINGS\t", 9) || !(end = strchr(reply + 9, '\t'))) {
        return -1;
    }
    const size_t length = static_cast<size_t>(end - (reply + 9));
    if (!length || length >= sizeof(number)) {
        return -1;
    }
    memcpy(number, reply + 9, length);
    number[length] = 0;
    if ((length > 1 && number[0] == '0') || nbt_parse_u64(number, &count, 0) ||
        count > NBT_SETTINGS_MAX || split(copy, reply, f, static_cast<size_t>(count) + 3)) {
        return -1;
    }
    // "live" or "restart", then any of "+files", "+autostart", "+autostart-paused",
    // "+shortcut<1-3>", "+update", "+version:<installed version>".
    char *rest = NULL, *token = strtok_r(f[2], "+", &rest);
    const bool live = token && !strcmp(token, "live");
    bool files = false, autostart = false, paused = false, update = false;
    int shortcut = 0;
    char version[sizeof(ui.settingsVersion)] = "";
    if (!live && (!token || strcmp(token, "restart"))) {
        return -1;
    }
    while ((token = strtok_r(NULL, "+", &rest))) {
        paused = paused || !strcmp(token, "autostart-paused");
        autostart = autostart || paused || !strcmp(token, "autostart");
        files = files || !strcmp(token, "files");
        update = update || !strcmp(token, "update");
        const bool entry = !strncmp(token, "shortcut", 8) && token[8] >= '1' &&
                           token[8] <= '0' + NBT_SHORTCUTS && !token[9];
        shortcut = entry ? token[8] - '0' : shortcut;
        if (!strncmp(token, "version:", 8)) {
            if (!token[8]) {
                return -1;
            }
            snprintf(version, sizeof(version), "%s", token + 8); // a longer one, cut
            continue;
        }
        if (strcmp(token, "files") && strcmp(token, "autostart") &&
            strcmp(token, "autostart-paused") && strcmp(token, "update") && !entry) {
            return -1;
        }
    }
    memset(&parsed, 0, sizeof(parsed));
    for (size_t i = 0; i < static_cast<size_t>(count); ++i) {
        if (nbt_settings_add(&parsed, f[i + 3])) {
            return -1;
        }
    }
    ui.settings = parsed;
    ui.liveSettings = live;
    ui.files.offered = files;
    ui.autostart = autostart;
    ui.autostartPaused = paused;
    ui.shortcut = shortcut;
    ui.settingsUpdate = update;
    strcpy(ui.settingsVersion, version);
    return 0;
}

} // namespace gui
} // namespace nbt
