// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/shortcut_ui.hpp"
#include "nbt/gui/reply_parser.hpp"
#include "nbt/gui/settings_sections.hpp"
#include "nbt/gui/shortcut_record.hpp"
#include "nbt/gui/view_builder.hpp"
#include "nbt/log.h"
#include "nbt/model/plugin_texts.hpp"
#include "nbt/util.h"
#include <stdio.h>
#include <string.h>
namespace nbt {
namespace gui {
namespace {

// The page of entry `slot`: No application, the applications, Move up, Move down.
enum RowKind { RowNone, RowApp, RowUp, RowDown };
struct Row {
    RowKind kind;
    size_t app; // RowApp: its index in ui.apps
};

size_t appRows(const UiController &ui) {
    return ui.appCount < kItems - 3 ? ui.appCount : kItems - 3;
}

size_t pickRows(const UiController &ui, Row *rows) {
    size_t n = 0;
    rows[n++] = Row{RowNone, 0};
    for (size_t i = 0; i < appRows(ui); ++i) {
        rows[n++] = Row{RowApp, i};
    }
    if (ui.shortcutApps[ui.shortcutSlot][0]) {
        if (ui.shortcutSlot > 0) {
            rows[n++] = Row{RowUp, 0};
        }
        if (ui.shortcutSlot + 1 < kShortcutEntries) {
            rows[n++] = Row{RowDown, 0};
        }
    }
    return n;
}

int slotOf(const UiController &ui, const char *app) {
    for (size_t i = 0; i < kShortcutEntries; ++i) {
        if (!strcmp(ui.shortcutApps[i], app)) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

void swapNext(UiController &ui, size_t a, size_t b) {
    char held[kIdMax + 1];
    memcpy(held, ui.shortcutNext[a], sizeof(held));
    memcpy(ui.shortcutNext[a], ui.shortcutNext[b], sizeof(held));
    memcpy(ui.shortcutNext[b], held, sizeof(held));
}

void leave(UiController &ui) {
    if (ui.shortcutsChanged) { // the names, applied with the restart (setup_ui.hpp)
        ui.go(RestartIdrive);
        ui.restartRename = 1;
        ui.restartFromShortcuts = 1;
        return;
    }
    ui.go(SettingsSections);
    ui.focus = SectionShortcuts;
}

void pick(UiController &ui) {
    Row rows[kItems];
    const size_t n = pickRows(ui, rows);
    if (ui.focus >= n) {
        return;
    }
    const size_t slot = ui.shortcutSlot;
    memcpy(ui.shortcutNext, ui.shortcutApps, sizeof(ui.shortcutNext));
    size_t landed = slot;
    const Row &row = rows[ui.focus];
    if (row.kind == RowNone) {
        ui.shortcutNext[slot][0] = 0;
    } else if (row.kind == RowApp) {
        const char *app = ui.apps[row.app];
        const int other = slotOf(ui, app);
        if (other >= 0 && static_cast<size_t>(other) != slot) {
            swapNext(ui, slot, static_cast<size_t>(other)); // the two swap places
        } else {
            const size_t length = strlen(app); // ids fit (kIdMax), as LIST gave them
            memcpy(ui.shortcutNext[slot], app, length < kIdMax ? length + 1 : kIdMax + 1);
            ui.shortcutNext[slot][kIdMax] = 0;
        }
    } else {
        landed = row.kind == RowUp ? slot - 1 : slot + 1;
        swapNext(ui, slot, landed);
    }
    ui.shortcutSlot = landed;
    if (!memcmp(ui.shortcutNext, ui.shortcutApps, sizeof(ui.shortcutNext))) {
        ui.go(Shortcuts);
        ui.focus = landed;
        return;
    }
    ui.queued = R_SHORTCUT;
}

void name(const char *app, char *out, size_t size) {
    model::pluginTextsName(app, out, size);
}

} // namespace

bool shortcutPress(UiController &ui, Key key) {
    if (ui.screen == Shortcuts) {
        if (key == KeyBack) {
            leave(ui);
        } else if (key == KeySelect && ui.focus < kShortcutEntries) {
            ui.shortcutSlot = ui.focus;
            ui.message[0] = 0;
            ui.go(ShortcutPick);
            const size_t at = ui.shortcutApps[ui.shortcutSlot][0]
                                  ? ui.appIndex(ui.shortcutApps[ui.shortcutSlot])
                                  : ui.appCount;
            ui.focus = at < appRows(ui) ? 1u + at : 0u; // its application, else No application
        }
        return true;
    }
    if (ui.screen == ShortcutPick) {
        if (key == KeyBack) {
            ui.go(Shortcuts);
            ui.focus = ui.shortcutSlot;
        } else if (key == KeySelect) {
            pick(ui);
        }
        return true;
    }
    return false;
}

bool shortcutRequest(const UiController &ui, int kind, Request &request) {
    if (kind == R_SHORTCUTS) {
        snprintf(request.command, sizeof(request.command), "SHORTCUTS");
        return true;
    }
    if (kind != R_SHORTCUT) {
        return false;
    }
    snprintf(request.command, sizeof(request.command), "SHORTCUTS SET %s %s %s",
             ui.shortcutNext[0][0] ? ui.shortcutNext[0] : "-",
             ui.shortcutNext[1][0] ? ui.shortcutNext[1] : "-",
             ui.shortcutNext[2][0] ? ui.shortcutNext[2] : "-");
    return true;
}

int shortcutReply(UiController &ui, int kind, const char *reply) {
    if (kind == R_SHORTCUTS) {
        if (ReplyParser::isError(reply)) {
            ui.go(SettingsSections);
            ui.focus = SectionShortcuts;
            textf(ui.message, sizeof(ui.message), T_CANNOT_READ_SETTINGS);
            return 0;
        }
        // "SHORTCUTS\t<a>\t<b>\t<c>", empty for none.
        char apps[kShortcutEntries][kIdMax + 1];
        const char *at = !strncmp(reply, "SHORTCUTS\t", 10) ? reply + 10 : NULL;
        for (size_t i = 0; at && i < kShortcutEntries; ++i) {
            const char *end = i + 1 < kShortcutEntries ? strchr(at, '\t') : at + strlen(at);
            const size_t length = end ? static_cast<size_t>(end - at) : kIdMax + 1;
            if (length > kIdMax) {
                at = NULL;
                break;
            }
            memcpy(apps[i], at, length);
            apps[i][length] = 0;
            if (length && !nbt_token_valid(apps[i], kIdMax, 0)) {
                at = NULL;
                break;
            }
            at = end + (i + 1 < kShortcutEntries ? 1 : 0);
        }
        if (!at || *at) {
            ui.fail(1, text(T_WORKER_PROTOCOL_ERROR));
            return -1;
        }
        memcpy(ui.shortcutApps, apps, sizeof(apps));
        return 0;
    }
    const bool saved = !strcmp(reply, "OK");
    if (!saved && !ReplyParser::isError(reply)) {
        ui.fail(1, text(T_WORKER_PROTOCOL_ERROR));
        return -1;
    }
    ui.go(Shortcuts);
    ui.focus = ui.shortcutSlot;
    if (saved) {
        memcpy(ui.shortcutApps, ui.shortcutNext, sizeof(ui.shortcutApps));
        ui.shortcutsChanged = 1;
        nbt_logf("App shortcuts: %s | %s | %s", ui.shortcutApps[0], ui.shortcutApps[1],
                 ui.shortcutApps[2]);
    } else {
        textf(ui.message, sizeof(ui.message), T_CANNOT_SAVE_SETTING);
    }
    return 0;
}

size_t shortcutItemCount(const UiController &ui) {
    if (ui.screen == Shortcuts) {
        return kShortcutEntries;
    }
    Row rows[kItems];
    return ui.screen == ShortcutPick ? pickRows(ui, rows) : 0;
}

void shortcutView(const UiController &ui, UiView &v) {
    char label[kTextMax + 1], app[kIdMax + 1], number[4];
    if (ui.message[0]) {
        ViewBuilder::formatText(v.lines[v.lineCount++], sizeof(v.lines[0]), "%s", ui.message);
    }
    if (ui.screen == Shortcuts) {
        textf(v.title, sizeof(v.title), T_SHORTCUTS);
        ViewBuilder::addWrapped(&v, text(T_SHORTCUTS_NOTE));
        for (size_t i = 0; i < kShortcutEntries; ++i) {
            snprintf(number, sizeof(number), "%u", static_cast<unsigned>(i + 1));
            name(ui.shortcutApps[i], app, sizeof(app));
            textf(label, sizeof(label), T_SHORTCUT_ROW, number,
                  app[0] ? app : text(T_SHORTCUT_EMPTY));
            ViewBuilder::formatText(v.items[v.itemCount++], sizeof(v.items[0]), "%s", label);
        }
        return;
    }
    snprintf(number, sizeof(number), "%u", static_cast<unsigned>(ui.shortcutSlot + 1));
    textf(v.title, sizeof(v.title), T_SHORTCUT_TITLE, number);
    Row rows[kItems];
    const size_t n = pickRows(ui, rows);
    for (size_t r = 0; r < n && v.itemCount < kItems; ++r) {
        label[0] = 0;
        if (rows[r].kind == RowNone) {
            textf(label, sizeof(label), T_SHORTCUT_NO_APP);
        } else if (rows[r].kind == RowUp || rows[r].kind == RowDown) {
            textf(label, sizeof(label), rows[r].kind == RowUp ? T_MOVE_UP : T_MOVE_DOWN);
            v.itemStyle[v.itemCount] = ItemAction;
        } else {
            const char *id = ui.apps[rows[r].app];
            const int other = slotOf(ui, id);
            name(id, app, sizeof(app));
            snprintf(number, sizeof(number), "%d", other + 1);
            if (other < 0) {
                ViewBuilder::formatText(label, sizeof(label), "%s", app);
            } else if (static_cast<size_t>(other) == ui.shortcutSlot) {
                textf(label, sizeof(label), T_CURRENT_CHOICE, app);
            } else {
                textf(label, sizeof(label), T_SHORTCUT_ELSEWHERE, app, number);
            }
        }
        ViewBuilder::formatText(v.items[v.itemCount++], sizeof(v.items[0]), "%s", label);
    }
}

void shortcutStartPoll(UiController &ui, uint64_t nowMs) {
    static uint64_t nextMs = 0;
    if (nowMs < nextMs || ui.screen != Apps || ui.queued || ui.inputBusy() || ui.stopping) {
        return;
    }
    nextMs = nowMs + 300;
    ShortcutRecord record;
    if (!shortcutRecordRead(shortcutRecordPath(), record) || !shortcutRecordDue(record, 0, nowMs)) {
        return;
    }
    const bool start = record.word == ShortcutStart && ui.appIndex(record.app) < ui.appCount;
    record.word = ShortcutTaken;
    if (!shortcutRecordWrite(shortcutRecordPath(), record) || !start) {
        return;
    }
    snprintf(ui.target, sizeof(ui.target), "%s", record.app);
    nbt_logf("App shortcut: starting %s", ui.target);
    ui.queued = R_START;
    ui.message[0] = 0; // its row says "starting"
}

} // namespace gui
} // namespace nbt
