// SPDX-License-Identifier: MPL-2.0
/* The manager's own installation. Once the list shows, the GUI asks the worker
 * to bring the launcher and the iDrive plugin to the confirmed release (SETUP);
 * while an update is on trial it asks again after the health check. When the
 * plugin was replaced, iDrive loads it only after a restart: the driver is
 * asked, "Later" focused, and only "Restart head unit" sends IDRIVE RESTART.
 * That request runs OnOffDSICommander appreset, which restarts the whole head
 * unit (the user, 2026-11-18), not iDrive alone. While the update is on trial
 * the list shows a modal with the check's progress (the launcher confirms
 * after NBT_HEALTHY_MS), so the question follows in the same sitting.
 * After an App shortcut change the list asks the same question: Restart first
 * writes the entries' names (SETUP NAMES), then restarts; Later changes
 * nothing in iDrive's folder. */
#include "nbt/gui/setup_ui.hpp"
#include "nbt/gui/autostart_ui.hpp"
#include "nbt/gui/files_ui.hpp"
#include "nbt/gui/language_ui.hpp"
#include "nbt/gui/reply_parser.hpp"
#include "nbt/gui/settings_sections.hpp"
#include "nbt/gui/shortcut_record.hpp"
#include "nbt/gui/shortcut_ui.hpp"
#include "nbt/gui/tools_ui.hpp"
#include "nbt/log.h"
#include <stdio.h>
#include <string.h>
namespace nbt {
namespace gui {

namespace {

/* An App shortcut starts its application, now or in a moment: no question in its place. */
bool shortcutStarts(const UiController &ui, uint64_t nowMs) {
    ShortcutRecord record;
    return ui.launching[0] || ui.handover || ui.appRun ||
           (shortcutRecordRead(shortcutRecordPath(), record) && record.word == ShortcutStart &&
            shortcutRecordDue(record, 0, nowMs));
}

} // namespace

bool renameQuestionDue(const UiController &ui, uint64_t nowMs) {
    return ui.renameDue && ui.screen == Apps && !ui.queued && !ui.outstanding && !ui.holding &&
           !ui.stopping && !ui.trialSinceMs && !ui.setupDue && !shortcutStarts(ui, nowMs);
}

bool setupNow(const UiController &ui, uint64_t nowMs) {
    return ui.setupDue && ui.screen == Apps && !ui.holding && nowMs >= ui.setupAtMs;
}

bool setupPress(UiController &ui, Key key) {
    if (ui.screen != RestartIdrive) {
        return false;
    }
    if (ui.queued == R_SETUP_NAMES || ui.outstanding == R_SETUP_NAMES) {
        return true; // the names are being written: the restart follows
    }
    if (key == KeyBack || ui.focus == 0) {
        if (ui.restartFromTools) { // Settings > Tools: back to the menu it came from
            ui.restartFromTools = 0;
            ui.go(Tools);
            ui.focus = kToolRestart;
        } else if (ui.restartFromShortcuts) { // Settings > App shortcuts
            ui.go(SettingsSections);
            ui.focus = SectionShortcuts;
        } else {
            ui.go(Apps);
        }
    } else if (!ui.queued && !ui.outstanding) {
        // Every restart from the manager applies the App shortcut names first
        // (the plugin's text database), then restarts.
        ui.queued = R_SETUP_NAMES;
    }
    return true;
}

bool setupRequest(int kind, Request &request) {
    if (kind == R_SETUP) {
        snprintf(request.command, sizeof(request.command), "SETUP");
        request.timeoutMs = 120000; // a plugin replacement copies and syncs about 1 MB
        return true;
    }
    if (kind == R_SETUP_NAMES) {
        snprintf(request.command, sizeof(request.command), "SETUP NAMES");
        request.timeoutMs = 120000;
        return true;
    }
    if (kind == R_IDRIVE_RESTART) {
        snprintf(request.command, sizeof(request.command), "IDRIVE RESTART");
        return true;
    }
    return false;
}

int setupReply(UiController &ui, int kind, const char *reply, uint64_t now) {
    if (kind >= R_FILES) {
        return filesReply(ui, kind, reply, now);
    }
    if (kind == R_IDRIVE_RESTART) {
        /* Titled Tools only when asked from there; after a plugin update it
         * stays an installation's result. */
        const int resultKind = ui.restartFromTools ? R_IDRIVE_RESTART : 0;
        if (!strcmp(reply, "OK")) {
            restartHeadUnit(ui, resultKind); // a dialog, no input, until it goes down
        } else {
            ui.showResult(text(T_CANNOT_RESTART), text(T_SWITCH_OFF_ON), resultKind);
        }
        return 0;
    }
    if (kind == R_SSH_ENABLE) {
        return toolsReply(ui, kind, reply);
    }
    if (kind >= R_SELFTEST_PREPARE && kind <= R_SELFTEST_LAST) {
        return selfTestReply(ui, kind, reply);
    }
    if (kind == R_LANGUAGE) {
        return languageReply(ui, reply);
    }
    if (kind == R_AUTOSTART) {
        return autostartReply(ui, reply);
    }
    if (kind == R_SHORTCUT || kind == R_SHORTCUTS) {
        return shortcutReply(ui, kind, reply);
    }
    if (kind == R_SETUP_NAMES) { // then the restart the driver chose
        const bool trial =
            !strncmp(reply, "SETUP\ttrial", 10) || !strncmp(reply, "SETUP\tbusy", 10);
        if (ui.restartRename && (trial || ReplyParser::isError(reply))) {
            ui.renameDue = trial ? 1 : 0; // asked again once the update's check is over
            ui.showResult(text(T_CANNOT_RESTART), text(trial ? T_ST_BUSY : T_CANNOT_SAVE_SETTING));
            return 0;
        }
        if (strncmp(reply, "SETUP\t", 6) && !ReplyParser::isError(reply)) {
            return -1;
        }
        nbt_logf("restarting the head unit (App shortcut names: %s)", reply + 6);
        ui.queued = R_IDRIVE_RESTART;
        return 0;
    }
    if (kind != R_SETUP) {
        return -1;
    }
    ui.setupDue = 0;
    // "\tnames": App shortcut assignments the entries are not named after yet.
    char head[24];
    const size_t length = strlen(reply);
    const bool names =
        length > 6 && length < sizeof(head) && !strcmp(reply + length - 6, "\tnames");
    if (names) {
        memcpy(head, reply, length - 6);
        head[length - 6] = 0;
        reply = head;
    }
    const bool trial = !strcmp(reply, "SETUP\ttrial");
    if (ui.trialSinceMs && !trial && strcmp(reply, "SETUP\tbusy")) {
        ui.trialSinceMs = 0; // confirmed: the modal makes way for the result
        textf(ui.message, sizeof(ui.message), T_MANAGER_UPDATED, ui.version);
    }
    if (trial || !strcmp(reply, "SETUP\tbusy")) {
        // On trial the page shows the check, asked again until it is over.
        if (trial && !ui.trialSinceMs) {
            ui.trialSinceMs = now ? now : 1;
        }
        ui.setupDue = 1;
        ui.setupAtMs = now + (trial ? kTrialPollMs : kSetupRetryMs);
    } else if (!strcmp(reply, "SETUP\tplugin") || !strcmp(reply, "SETUP\tboth")) {
        nbt_logf("the iDrive entry was updated; asking to restart the head unit");
        if (ui.screen == Apps) {
            ui.go(RestartIdrive);
        }
    } else if (ReplyParser::isError(reply)) {
        nbt_logf("the launcher or the iDrive entry could not be updated");
    } else if (strcmp(reply, "SETUP\tcurrent") && strcmp(reply, "SETUP\tlauncher")) {
        return -1;
    }
    // Asked at once (the restart applies them), but not in place of an application an App
    // shortcut starts: a driver who said Later gets it, and the question after it.
    if (names && ui.screen == Apps && !ui.trialSinceMs && !shortcutStarts(ui, now)) {
        ui.go(RestartIdrive);
        ui.restartRename = 1;
    } else if (names) {
        ui.renameDue = 1;
    }
    return 0;
}

void setupView(const UiController &ui, UiView &v) {
    textf(v.title, sizeof(v.title), T_RESTART_QUESTION);
    if (ui.restartRename) { // App shortcut names: applied only with the restart
        textf(v.lines[v.lineCount++], sizeof(v.lines[0]), T_NAMES_ON_RESTART);
    } else if (!ui.restartFromTools) { // Tools asks without the plugin update's lines
        textf(v.lines[v.lineCount++], sizeof(v.lines[0]), T_ENTRY_UPDATED);
        textf(v.lines[v.lineCount++], sizeof(v.lines[0]), T_LOADS_ON_RESTART);
    }
    textf(v.lines[v.lineCount++], sizeof(v.lines[0]), T_RESTART_LIKE_OFF_ON);
    textf(v.items[v.itemCount++], sizeof(v.items[0]), T_LATER);
    v.itemStyle[v.itemCount] = ItemAction;
    textf(v.items[v.itemCount++], sizeof(v.items[0]), T_RESTART_HEAD_UNIT);
    v.confirmCard = true;
}

} // namespace gui
} // namespace nbt
