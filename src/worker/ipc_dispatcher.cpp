// SPDX-License-Identifier: MPL-2.0
#include "nbt/worker/ipc_dispatcher.hpp"

#include "nbt/app_host.h"
#include "nbt/app_settings.h"
#include "nbt/autostart.h"
#include "nbt/bridge.h"
#include "nbt/core/secure.hpp"
#include "nbt/core/text.hpp"
#include "nbt/fs.h"
#include "nbt/install_progress.h"
#include "nbt/log.h"
#include "nbt/manager_settings.h"
#include "nbt/storage/phone_store.hpp"
#include "nbt/transaction.h"
#include "nbt/util.h"
#include "nbt/worker/wifi_direct.hpp"

#include <errno.h>
#include <stdio.h>
#include <string.h>

namespace nbt {
namespace worker {
namespace {

char *word(char **cursor) {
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

bool terminateLine(char *list, size_t capacity, size_t used) {
    if (used + 2 > capacity) {
        return false;
    }
    list[used] = '\n';
    list[used + 1] = 0;
    return true;
}

} // namespace

IpcDispatcher::IpcDispatcher(storage::ManagedRoot &root, Worker &worker, WebServer &web,
                             WifiDirectJob &wfd, ControlProtocol &control)
    : root_(root), worker_(worker), web_(web), wfd_(wfd), control_(control),
      files_(root, worker, web, control) {
}

core::Status IpcDispatcher::handleSettings(bool setting, char *cursor) {
    nbt_settings settings;
    nbt_autostart autostart = {0, 0};
    int mode = 0, live = 0, files = 0, update = 0; // update: disabled until updated (app_compat.h)
    char shortcut = 0;                             // its App shortcut entry, '1'-'3'
    char version[NBT_VERSION_MAX + 1] = "";        // the installed version, its page shows
    char *app = word(&cursor);
    char *key = setting ? word(&cursor) : NULL;
    char *val = setting ? word(&cursor) : NULL;
    char *option = setting ? NULL : word(&cursor);
    if (option) {
        if (strcmp(option, "live")) {
            return control_.respond("ERR invalid-command\n");
        }
        mode = 1;
    }
    if (!app || cursor || (setting && (!key || !val)) || !nbt_token_valid(app, NBT_ID_MAX, 0)) {
        return control_.respond("ERR invalid-command\n");
    }
    const bool manager = !strcmp(app, "manager");
    if (!manager && nbt_fs_exists(root_.legacy(), NBT_FS_PROFILE, app, NULL) != 1) {
        return control_.respond("ERR invalid-command\n");
    }
    if (setting && manager) {
        if (nbt_manager_settings_set(root_.legacy(), key, val)) {
            return control_.respond("ERR settings\n");
        }
        if (!strcmp(key, "debug_log") && !strcmp(val, "on") &&
            nbt_log_open(root_.legacy(), "worker") > 0) {
            nbt_logf("debug log switched on");
        }
        return control_.respond("OK\n");
    }
    if (setting && worker_.state().updateLock.valid() && !strcmp(app, worker_.state().app)) {
        return control_.respond("ERR settings\n");
    }
    if (setting) {
        return control_.respond(
            nbt_app_settings_set(root_.legacy(), app, key, val) ? "ERR settings\n" : "OK\n");
    }
    if (manager ? nbt_manager_settings_load(root_.legacy(), &settings)
                : nbt_app_settings_load(root_.legacy(), app, &settings)) {
        return control_.respond("ERR settings\n");
    }
    if (mode && !manager) {
        nbt_installed installed;
        nbt_bridge_provider provider;
        nbt_bridge_version grant;
        nbt_bridge_current(&provider);
        if (nbt_tx_installed(root_.legacy(), app, &installed)) {
            return control_.respond("ERR settings\n");
        }
        // "+version:<v>": a plain version only (never a '+', a tab or a space).
        if (installed.version[0] && strspn(installed.version, "0123456789abcdefghijklmnopqrstuvwxyz"
                                                              "ABCDEFGHIJKLMNOPQRSTUVWXYZ.-_~") ==
                                        strlen(installed.version)) {
            snprintf(version, sizeof(version), "%s", installed.version);
        }
        update = nbt_bridge_check(&installed.bridge, &provider, provider.versions[0].caps, &grant,
                                  NULL, 0) != 0;
        live = !update && nbt_bridge_cap_has(grant.caps, "live-settings");
        files = !update && nbt_bridge_cap_has(grant.caps, "files"); // its page offers Files
        // Start with the car: shown as off when its record cannot be read.
        if (nbt_autostart_load(root_.legacy(), app, &autostart)) {
            autostart.enabled = 0;
        }
        char apps[NBT_SHORTCUTS][NBT_ID_MAX + 1];
        for (unsigned i = 0; !nbt_manager_shortcuts_load(root_.legacy(), apps) && i < NBT_SHORTCUTS;
             ++i) {
            shortcut = strcmp(apps[i], app) ? shortcut : '1' + static_cast<char>(i);
        }
    }
    const bool paused = autostart.failures >= NBT_AUTOSTART_FAILURE_LIMIT;
    char list[2048];
    const char shortcutFlag[] = {'+', 's', 'h', 'o', 'r', 't', 'c', 'u', 't', shortcut, 0};
    int length = snprintf(list, sizeof(list), "SETTINGS\t%u%s%s%s%s%s%s%s%s",
                          static_cast<unsigned>(settings.count), mode ? "\t" : "",
                          mode ? (live ? "live" : "restart") : "", files ? "+files" : "",
                          !autostart.enabled ? ""
                          : paused           ? "+autostart-paused"
                                             : "+autostart",
                          shortcut ? shortcutFlag : "", update ? "+update" : "",
                          version[0] ? "+version:" : "", version);
    if (length < 0 || length >= static_cast<int>(sizeof(list))) {
        return core::Status::error(ERANGE, "settings too large");
    }
    size_t used = static_cast<size_t>(length);
    for (size_t i = 0; i < settings.count; ++i) {
        if (used + 2 >= sizeof(list)) {
            return core::Status::error(ERANGE, "settings too large");
        }
        list[used++] = '\t';
        length = nbt_setting_format(&settings.items[i], list + used, sizeof(list) - used);
        if (length < 0) {
            return core::Status::error(ERANGE, "settings too large");
        }
        used += static_cast<size_t>(length);
    }
    if (!terminateLine(list, sizeof(list), used)) {
        return core::Status::error(ERANGE, "settings too large");
    }
    return control_.respond(list);
}

core::Status IpcDispatcher::handleSession(char *cursor, uint64_t nowMs) {
    char *app = word(&cursor);
    char *iface = word(&cursor);
    char *portText = word(&cursor);
    if (app && iface && !portText) {
        portText = iface;
        iface = app;
        app = NULL;
    }
    core::Result<uint64_t> parsedPort =
        core::parseU64(core::StringRef(portText ? portText : ""), false);
    if (!iface || !portText || cursor || !parsedPort.get() || parsedPort.value() > 65535 ||
        strlen(iface) >= sizeof(sessionIface_) || (app && strlen(app) >= sizeof(sessionApp_))
#ifndef NBT_TESTING
        || !parsedPort.value()
#endif
    ) {
        return control_.respond("ERR invalid-command\n");
    }
    // USB only / Off: no Wi-Fi Direct preparation for a session that may not
    // listen; the car says which mode is set instead of "Wi-Fi unavailable".
    const storage::ConnectionMode mode = storage::PhoneStore(root_).connectionMode();
    if (!storage::connectionAllowsWifi(mode)) {
        char refused[32];
        snprintf(refused, sizeof(refused), "ERR connection-%s\n",
                 storage::connectionModeCode(mode));
        return control_.respond(refused);
    }
    web_.close(worker_);
    if (!worker_.openSession(app, nowMs).ok()) {
        return control_.respond("ERR session\n");
    }
    snprintf(sessionApp_, sizeof(sessionApp_), "%s", app ? app : "");
    snprintf(sessionIface_, sizeof(sessionIface_), "%s", iface);
    sessionPort_ = static_cast<unsigned>(parsedPort.value());
    if (wfd_.required(iface)) {
        if (!wfd_.start(iface, nowMs)) {
            ReadyWifiCredentials none;
            return finishSession(false, none, nowMs);
        }
        sessionPending_ = true; // answered by poll() once prepared, up to 10 s later
        return core::Status();
    }
    ReadyWifiCredentials wifi; // nothing to prepare on this interface
    return finishSession(true, wifi, nowMs);
}

core::Status IpcDispatcher::handleApprove(char *cursor, uint64_t nowMs) {
    core::SecureBytes<32> digest;
    char *hex = word(&cursor);
    char *mode = word(&cursor);
    if (!hex || !mode || cursor ||
        !core::hexDecode(core::StringRef(hex), core::Span<uint8_t>(digest.data(), digest.size()))
             .ok() ||
        (strcmp(mode, "normal") && strcmp(mode, "recovery"))) { // the same since 0.20.2
        return control_.respond("ERR invalid-command\n");
    }
    const core::Status approved = worker_.approve(digest.data(), nowMs);
    return control_.respond(approved.ok() ? "OK installing\n" : "ERR install\n");
}

core::Status IpcDispatcher::dispatch(char *line, uint64_t nowMs) {
    if (control_.negotiated() && !strncmp(line, "PHONE ", 6)) {
        return handlePhone(line, nowMs);
    }
    char *cursor = line;
    char *name = word(&cursor);
    if (!name) {
        return control_.respond("ERR invalid-command\n");
    }
    if (!control_.negotiated()) {
        if (strcmp(name, "HELLO") || !cursor || strcmp(cursor, "1")) {
            return control_.respond("ERR protocol-version\n");
        }
        control_.setNegotiated(true);
        return control_.respond("HELLO\t1\n");
    }
    if (!strcmp(name, "STATUS") && !cursor) {
        return handleStatus();
    }
    if (!strcmp(name, "PROGRESS") && !cursor) { // polled on the install screen
        unsigned step = 0, percent = 0;
        nbt_install_step_read(&step, &percent);
        char reply[32];
        snprintf(reply, sizeof(reply), "PROGRESS\t%u\t%u\n", step, percent);
        return control_.respond(reply);
    }
    if (!strcmp(name, "FILES")) { // polled while importing; it logs what it changes
        return files_.handle(cursor, nowMs);
    }
    if (strcmp(name, "LIST") && strcmp(name, "RUNNING")) {
        nbt_logf("command %s", name);
    }
    if (!strcmp(name, "LIST") && !cursor) {
        return handleList();
    }
    if (!strcmp(name, "QUIT") && !cursor) {
        control_.quit();
        return control_.respond("OK\n");
    }
    if (!strcmp(name, "CANCEL") && !cursor) {
        web_.dropClients(worker_);
        worker_.cancel(nowMs);
        wfd_.endSession();
        char ignored[32];
        (void)web_.api().local("PHONE CLOSE", nowMs, core::Span<char>(ignored, sizeof(ignored)));
        return control_.respond("OK\n");
    }
    if (!strcmp(name, "STOP") || !strcmp(name, "REMOVE")) {
        char *app = word(&cursor);
        char *mode = word(&cursor);
        const bool fault = mode && !strcmp(name, "STOP") && !strcmp(mode, "fault");
        if (cursor || (mode && !fault)) {
            return control_.respond("ERR invalid-command\n");
        }
        return handleStopRemove(name[0] == 'R', app, fault, nowMs);
    }
    if (!strcmp(name, "UNBLOCK")) {
        char *app = word(&cursor);
        return cursor ? control_.respond("ERR invalid-command\n") : handleUnblock(app);
    }
    if (!strcmp(name, "RUNNING") && (!cursor || !strcmp(cursor, "status"))) {
        return handleRunning(cursor);
    }
    if (!strcmp(name, "SERVICES") && !cursor) {
        return handleServices();
    }
    if (!strcmp(name, "AUTOSTART")) {
        return handleAutostart(cursor);
    }
    if (!strcmp(name, "SETTINGS") || !strcmp(name, "SET")) {
        return handleSettings(!strcmp(name, "SET"), cursor);
    }
    if (!strcmp(name, "START")) {
        return handleStart(cursor, nowMs);
    }
    if (!strcmp(name, "SESSION")) {
        return handleSession(cursor, nowMs);
    }
    if (!strcmp(name, "APPROVE")) {
        return handleApprove(cursor, nowMs);
    }
    if (!strcmp(name, "BATCH")) {
        return cursor ? control_.respond("ERR invalid-command\n") : handleBatch();
    }
    if (!strcmp(name, "SETUP")) {
        return handleSystem(true, cursor);
    }
    if (!strcmp(name, "IDRIVE")) {
        return handleSystem(false, cursor);
    }
    if (!strcmp(name, "SSH")) {
        return handleSsh(cursor);
    }
    if (!strcmp(name, "SHORTCUTS")) {
        return handleShortcuts(cursor);
    }
    if (!strcmp(name, "SELFTEST")) {
        return handleSelfTest(cursor, nowMs);
    }
    return control_.respond("ERR invalid-command\n");
}

} // namespace worker
} // namespace nbt
