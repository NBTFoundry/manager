// SPDX-License-Identifier: MPL-2.0
#include "shortcut.hpp"

#include "entry_guard.hpp"
#include "launcher_spawn.hpp"
#include "main_menu_guard.hpp"
#include "nbt/gui/shortcut_record.hpp"
#include "nbt/log.h"

#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace nbt {
namespace plugin {
namespace {

// App shortcut 1-3's raActions (NbtManager.xml): ids no model or component uses.
const unsigned kShortcutActions[3] = {102, 202, 302};
uint64_t pressedMs = 0; // 0: no press waiting for its answer
// Their entryButtons (NbtManager.xml) and RHMI property 3, visible: BMW's
// SecurityMenu ships its entries hidden and shows them from code. Ours start
// visible, so they stay usable should hiding fail.
const unsigned kEntryButtons[3] = {101, 201, 301};
const unsigned kVisibleProperty = 3;
int entriesShown = -1; // bit n: entry n + 1 shown; -1 until first applied

/* Bit n set: manager/shortcuts has an application on line n + 1. No file, or
 * one the manager would not have written: none. */
unsigned assignedEntries() {
    int flags = O_RDONLY | O_NONBLOCK;
#ifdef O_NOFOLLOW
    flags |= O_NOFOLLOW;
#endif
    const int fd = open("/var/opt/nbt-manager/manager/shortcuts", flags);
    if (fd < 0) {
        return 0;
    }
    struct stat st;
    char text[3 * 50 + 1];
    const bool owned = !fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_uid == geteuid() &&
                       st.st_nlink == 1 && !(st.st_mode & 0077);
    const ssize_t n = owned ? read(fd, text, sizeof(text) - 1) : -1;
    close(fd);
    unsigned bits = 0, line = 0, length = 0;
    for (ssize_t i = 0; i < n && line < 3; ++i) {
        if (text[i] == '\n') {
            bits |= length && length <= 48 ? 1u << line : 0u;
            ++line;
            length = 0;
        } else {
            ++length;
        }
    }
    return bits;
}

bool press(unsigned slot) {
    static const char *const kModes[] = {"--shortcut1", "--shortcut2", "--shortcut3"};
    (void)nbt_log_open_path(NBT_LOG_PATH, "plugin");
    nbt_logf("App shortcut %u pressed", slot);
    pressedMs = nowMs();
    // The worker only signals or writes a line: no preloads, as for the door.
    if (!spawnLauncher(kModes[slot - 1], false)) {
        pressedMs = 0;
    }
    return true;
}

bool onFirst(void *, const bmw::Parcel &) {
    return press(1);
}
bool onSecond(void *, const bmw::Parcel &) {
    return press(2);
}
bool onThird(void *, const bmw::Parcel &) {
    return press(3);
}

// iDrive's events for the entries' states (type 1 focus, 11 visible): logged
// only, as evidence of what reaches the plugin from these pluginApps.
template <unsigned Slot, unsigned Type> bool onState(void *, const bmw::Parcel &parcel) {
    bool on = false;
    parcel.readBool(on);
    (void)nbt_log_open_path(NBT_LOG_PATH, "plugin");
    nbt_logf("App shortcut %u: state %s %d", Slot, Type == 1 ? "focus" : "visible", on ? 1 : 0);
    return true;
}

} // namespace

void addHandler(bmw::PluginApp *app, unsigned id, unsigned type,
                bool (*stub)(void *, const bmw::Parcel &)) {
    bmw::ActionDelegate delegate = {app, stub};
    app->addHandler(id, type, delegate);
}

void addShortcutHandlers(bmw::PluginApp *app) {
    bool (*const stubs[])(void *, const bmw::Parcel &) = {&onFirst, &onSecond, &onThird};
    for (unsigned i = 0; i < 3; ++i) {
        bmw::ActionDelegate delegate = {app, stubs[i]};
        app->addHandler(kShortcutActions[i], delegate);
    }
    bool (*const states[][2])(void *, const bmw::Parcel &) = {{&onState<1, 1>, &onState<1, 11>},
                                                              {&onState<2, 1>, &onState<2, 11>},
                                                              {&onState<3, 1>, &onState<3, 11>}};
    for (unsigned i = 0; i < 3; ++i) { // states 110, 210, 310 (NbtManager.xml)
        addHandler(app, 110 + 100 * i, 1, states[i][0]);
        addHandler(app, 110 + 100 * i, 11, states[i][1]);
    }
}

void pollShortcutEntries(bmw::PluginApp *app, uint64_t now) {
    entryGuardPoll(now);
    mainMenuGuardPoll(now); // App Manager's own entry
    const unsigned assigned = assignedEntries();
    // Before the first change iDrive shows all three (NbtManager.xml).
    const unsigned shown = entriesShown < 0 ? 7u : static_cast<unsigned>(entriesShown);
    if (assigned == shown) {
        entriesShown = static_cast<int>(assigned);
        return;
    }
    if (!entryGuardAllows()) {
        entriesShown = 7; // hiding off: they stay shown, nothing asked of iDrive
        return;
    }
    entryGuardOpen(now);
    for (unsigned i = 0; i < 3; ++i) {
        const bool show = ((assigned >> i) & 1u) != 0;
        if (show != (((shown >> i) & 1u) != 0)) {
            const bmw::Parcel visible(show);
            app->setProperty(kEntryButtons[i], kVisibleProperty, visible);
        }
    }
    (void)nbt_log_open_path(NBT_LOG_PATH, "plugin");
    nbt_logf("App shortcut entries shown:%s%s%s%s", assigned & 1u ? " 1" : "",
             assigned & 2u ? " 2" : "", assigned & 4u ? " 3" : "", assigned ? "" : " none");
    entriesShown = static_cast<int>(assigned);
}

bool shortcutPending() {
    return pressedMs != 0;
}

bool shortcutOpenDue(uint64_t now) {
    if (!pressedMs) {
        return false;
    }
    gui::ShortcutRecord record;
    if (gui::shortcutRecordRead(gui::kShortcutRecordPath, record) &&
        gui::shortcutRecordDue(record, pressedMs, now)) {
        pressedMs = 0;
        nbt_logf("App shortcut: opening the manager");
        return true;
    }
    if (now < pressedMs || now - pressedMs > gui::kShortcutFreshMs) {
        pressedMs = 0; // brought back (show), or the launcher failed: nothing to open
    }
    return false;
}

} // namespace plugin
} // namespace nbt
