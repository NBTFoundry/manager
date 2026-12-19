// SPDX-License-Identifier: MPL-2.0
/* SETUP, IDRIVE RESTART and SSH ENABLE: the GUI's requests about the manager's
 * own installation and the head unit (PROTOCOL.md). SETUP brings the stable
 * launcher and the iDrive plugin to the confirmed release; IDRIVE RESTART, sent
 * only after the driver chose it on the car, restarts iDrive so that it loads a
 * replaced plugin; SSH ENABLE starts the head unit's sshd, telnetd and qconn as
 * root until the next restart (docs/system-tools.md). */
#include "nbt/autostart.h"
#include "nbt/capture/protocol.h"
#include "nbt/fs.h"
#include "nbt/log.h"
#include "nbt/manager_refresh.h"
#include "nbt/manager_settings.h"
#include "nbt/storage/capture_install.hpp"
#include "nbt/util.h"
#include "nbt/worker/autostart_request.hpp"
#include "nbt/worker/ipc_dispatcher.hpp"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace nbt {
namespace worker {
namespace {

char *autostartWord(char **cursor) {
    char *start = *cursor;
    if (!start || !*start || *start == ' ') {
        return NULL;
    }
    char *space = strchr(start, ' ');
    if (space) {
        *space = 0;
        *cursor = space + 1;
    } else {
        *cursor = NULL;
    }
    return start;
}

} // namespace

core::Status IpcDispatcher::handleAutostart(char *cursor) {
    char output[64];
    char *app = autostartWord(&cursor);
    char *mode = autostartWord(&cursor);
    const AutostartResult result =
        cursor ? AutostartInvalid : autostartRequest(worker_, app, mode, core::Span<char>(output));
    return control_.respond(result == AutostartDone      ? output
                            : result == AutostartInvalid ? "ERR invalid-command\n"
                                                         : "ERR settings\n");
}

core::Status IpcDispatcher::handleSystem(bool setup, const char *cursor) {
    if (!setup) {
        if (!cursor || strcmp(cursor, "RESTART")) {
            return control_.respond("ERR invalid-command\n");
        }
        // A restart asked for is no failed start for the plugin's guards.
        if (nbt_fs_unlink(root_.legacy(), NBT_FS_ENTRIES_GUARD, "manager", NULL) &&
            errno != ENOENT) {
            nbt_logf("restart: the entries' guard stays (errno %d)", errno);
        }
        if (nbt_fs_unlink(root_.legacy(), NBT_FS_MAIN_MENU_GUARD, "manager", NULL) &&
            errno != ENOENT) {
            nbt_logf("restart: the main menu entry's guard stays (errno %d)", errno);
        }
        return control_.respond(nbt_system_restart_idrive() ? "ERR restart\n" : "OK\n");
    }
    // SETUP NAMES: the driver applies the App shortcut names, then restarts
    // the head unit (setup_ui.hpp): iDrive's entries are renamed only then.
    if (cursor && strcmp(cursor, "NAMES")) {
        return control_.respond("ERR invalid-command\n");
    }
    if (worker_.state().updateLock.valid()) {
        return control_.respond("SETUP\tbusy\n");
    }
    if (cursor && nbt_manager_shortcut_names_apply(root_.legacy())) {
        nbt_logf("setup: the App shortcut names could not be recorded (errno %d)", errno);
        return control_.respond("ERR setup\n");
    }
    const char *hmiRoot = "/opt/hmi/ID5/data/ro";
#ifdef NBT_TESTING
    hmiRoot = getenv("NBT_TEST_HMI_ROOT");
    if (!hmiRoot) {
        return control_.respond("ERR setup\n");
    }
#endif
    // A plugin replacement copies and syncs about 1 MB: on the worker's job,
    // the loop keeps answering meanwhile and the GUI's next commands wait.
    if (!worker_.startSetup(hmiRoot)) {
        return control_.respond("SETUP\tbusy\n");
    }
    setupPending_ = true;
    return core::Status();
}

core::Status IpcDispatcher::handleShortcuts(const char *cursor) {
    char apps[NBT_SHORTCUTS][NBT_ID_MAX + 1];
    if (!cursor) {
        char reply[16 + NBT_SHORTCUTS * (NBT_ID_MAX + 1)];
        if (nbt_manager_shortcuts_load(root_.legacy(), apps)) {
            return control_.respond("ERR settings\n");
        }
        snprintf(reply, sizeof(reply), "SHORTCUTS\t%s\t%s\t%s\n", apps[0], apps[1], apps[2]);
        return control_.respond(reply);
    }
    char copy[8 + NBT_SHORTCUTS * (NBT_ID_MAX + 2)];
    if (strncmp(cursor, "SET ", 4) || strlen(cursor + 4) >= sizeof(copy)) {
        return control_.respond("ERR invalid-command\n");
    }
    strcpy(copy, cursor + 4);
    char *save = NULL, *word = strtok_r(copy, " ", &save);
    unsigned n = 0;
    for (; word && n < NBT_SHORTCUTS; word = strtok_r(NULL, " ", &save), ++n) {
        if (strlen(word) > NBT_ID_MAX) {
            return control_.respond("ERR invalid-command\n");
        }
        strcpy(apps[n], strcmp(word, "-") ? word : "");
    }
    if (n != NBT_SHORTCUTS || word) {
        return control_.respond("ERR invalid-command\n");
    }
    if (nbt_manager_shortcuts_store(root_.legacy(), apps)) {
        return control_.respond("ERR settings\n");
    }
    nbt_logf("App shortcuts: %s | %s | %s", apps[0][0] ? apps[0] : "-", apps[1][0] ? apps[1] : "-",
             apps[2][0] ? apps[2] : "-");
    return control_.respond("OK\n");
}

core::Status IpcDispatcher::handleSsh(const char *cursor) {
    if (!cursor || strcmp(cursor, "ENABLE")) {
        return control_.respond("ERR invalid-command\n");
    }
    return control_.respond(nbt_system_enable_ssh() ? "ERR ssh\n" : "OK\n");
}

core::Status IpcDispatcher::finishSetup() {
    int result = 0;
    unsigned changed = 0;
    char error[160];
    if (!worker_.takeSetup(&result, &changed, error, sizeof(error))) {
        return core::Status();
    }
    setupPending_ = false;
    if (result < 0) {
        nbt_logf("setup: %s", error);
        return control_.respond("ERR setup\n");
    }
    if (result > 0) {
        return control_.respond("SETUP\ttrial\n");
    }
    static const char *const kReplies[] = {"SETUP\tcurrent\n", "SETUP\tlauncher\n",
                                           "SETUP\tplugin\n", "SETUP\tboth\n"};
    const unsigned replyBits =
        (changed & NBT_REFRESH_LAUNCHER) |
        ((changed & (NBT_REFRESH_PLUGIN | NBT_REFRESH_CAPTURE)) ? NBT_REFRESH_PLUGIN : 0u);
    if (changed & NBT_REFRESH_CAPTURE_REFUSED) {
        nbt_logf("setup: %s", error); // the shim's tests refused it; the rest stands
    }
    if (replyBits) {
        nbt_logf("setup: %s replaced", replyBits == 3   ? "launcher and plugin"
                                       : replyBits == 1 ? "launcher"
                                                        : "plugin");
        if (changed & NBT_REFRESH_CAPTURE) {
            char capStatus[64];
            const char *diagPath = NBT_CAPTURE_DIAG_PATH;
#ifdef NBT_TESTING
            const char *overridePath = getenv("NBT_CAPTURE_DIAG_SHM");
            if (overridePath && *overridePath) {
                diagPath = overridePath;
            }
#endif
            (void)nbt_capture_operational_status(diagPath, capStatus, sizeof(capStatus));
            nbt_logf("setup: capture shim updated (%s; iDrive restart required)", capStatus);
        }
    }
    // "\tnames": App shortcut assignments the entries are not named after yet;
    // the screen asks to restart, which applies them (setup_ui.hpp).
    if (nbt_manager_shortcut_names_pending(root_.legacy())) {
        char reply[32];
        const size_t length = strlen(kReplies[replyBits & 3u]) - 1;
        snprintf(reply, sizeof(reply), "%.*s\tnames\n", static_cast<int>(length),
                 kReplies[replyBits & 3u]);
        return control_.respond(reply);
    }
    return control_.respond(kReplies[replyBits & 3u]);
}

} // namespace worker
} // namespace nbt
