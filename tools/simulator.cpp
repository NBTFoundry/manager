// SPDX-License-Identifier: MPL-2.0
/* Desktop preview of the manager GUI (X11). It runs the real GUI controller
 * and renderer against a simulated worker with canned replies, to check the
 * look and navigation. It installs nothing and opens no network session.
 *
 * Keys: Up/Down or mouse wheel to move, Enter/Space or click to select (hold
 * on an application to move it), O for OPTION (its settings), Backspace/Escape/Left to go back, M
 * for the iDrive MENU key, Q or Ctrl+C to quit. On the pairing screen, U
 * simulates the phone: the first press opens the upload page, the second
 * uploads a package for "test". Starting an application closes the manager.
 * "test" then shows the test application's own screen (its background colour
 * from Settings) until Backspace/Escape (BACK) or M; the simulator then opens
 * the manager again, as it does at once for "media-player".
 * Languages: NBT_LANGUAGE is the Language setting (auto|en|fr|de|it|es|zh|ja,
 * default auto); NBT_SIM_CAR_LANGUAGE is iDrive's vehicle.language number
 * (nbt/model/language.hpp; 1 German, 6 French, 11 Chinese, 13 Japanese...),
 * unset as when the plugin reported none. Settings > Language changes it.
 * Themes: NBT_THEME is the Theme setting (auto|bmw|mini|supra, default auto);
 * NBT_SIM_CAR_MAKE is the car's make (bmw|mini|supra), unset as on a car that
 * reports none. Settings > Theme changes it.
 * Applications: NBT_SIM_APPS lists the installed ones instead of media-player
 * and test, comma-separated, for captures: `id` or `id|status`, which runs it
 * with that status line (android-auto|Connected,gauges,doom). NBT_SIM_UPLOAD
 * names the application U uploads (default test); NBT_SIM_RECEIVE_MS makes
 * that upload take this long, named after its first tenth (default: at once).
 * Usage: nbt-simulator [scale] */
#include "nbt/core/system.hpp"
#include "nbt/gui/frame.hpp"
#include "nbt/gui/shortcut_ui.hpp"
#include "nbt/gui/text.hpp"
#include "nbt/gui/theme.hpp"
#include "nbt/gui/ui_controller.hpp"
#include "nbt/gui/ui_renderer.hpp"
#include "nbt/model/language.hpp"
#include "nbt/settings.h"
#include "nbt/ui/motion.hpp"
#include "nbt/ui/qr.hpp"
#include "nbt/util.h"

#include <X11/XKBlib.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>

/* The frame: a 1440x540 panel's own size, as the car draws the menu (density
 * 2, nbt/ui/draw.hpp). NBT_SIM_FRAME=1280x480 gives that panel's; 720x270 the
 * menu at density 1, shown at scale 2. */
static int W = 1440, H = 540;

static volatile sig_atomic_t interrupted;
static void on_signal(int number) {
    (void)number;
    interrupted = 1;
}

/* Simulated worker: U opens the page and then uploads a package; an approved
 * installation completes after a short health check. */
/* Two applications by default; the first is running, to try stopping it from
 * its settings. NBT_SIM_APPS replaces them (sim_apps). */
#define APPS_MAX 16
static int app_count = 2;
static char apps[APPS_MAX][49] = {"media-player", "test"};
static char statuses[APPS_MAX][48];
static struct {
    int state; /* STATUS state number, see PROTOCOL.md */
    char app[48];
    unsigned installed; /* installed version number */
    uint64_t since_ms;
    char digest[65];
    int running[APPS_MAX];
    int stopping; /* index being stopped, or -1 */
    uint64_t stop_ms;
    int started; /* 1 + the application a START started: the manager closes */
    uint64_t started_ms;
    char message[64];
    int autostart[APPS_MAX]; /* Start with the car: 0 off, 1 on, 2 on but paused (media-player) */
} w = {0, "", 1, 0, "", {1, 0}, -1, 0, 0, 0, "-", {2, 0}};

/* NBT_SIM_RECEIVE_MS: how long U's upload takes to arrive, 0 for at once. */
static uint64_t receive_ms(void) {
    const char *value = getenv("NBT_SIM_RECEIVE_MS");
    return value ? (uint64_t)strtoul(value, NULL, 10) : 0;
}

/* NBT_SIM_START_MS: how long a started application takes to show, the
 * manager's wait on the screen meanwhile; 0 for at once. */
static uint64_t start_ms(void) {
    const char *value = getenv("NBT_SIM_START_MS");
    return value ? (uint64_t)strtoul(value, NULL, 10) : 0;
}

/* What the test application declares in its package. */
static const char kTestDeclared[] = "background|Background color|blue|blue,red,green,black";
static nbt_settings settings[APPS_MAX];
/* The manager's own (src/lifecycle/manager_settings.cpp), kept in memory here. */
static const char *const manager_declared[] = {
    "debug_log|Debug log|off|off,on",
    "invert|Invert knob|off|off,on",
    "release|Hand back controller|off|off,on",
    "native_audio|Native audio|interrupt|interrupt,media",
    "theme|Theme|auto|auto,bmw,mini,supra",
    "motion|Animations|on|on,off"};
static nbt_settings manager_settings;
static bool pairing = false, phonePending = false;

static void declare(void) {
    size_t i;
    for (i = 0; i < (size_t)app_count; ++i) {
        if (!strcmp(apps[i], "test") && nbt_settings_add(&settings[i], kTestDeclared)) {
            abort();
        }
    }
    for (i = 0; i < sizeof(manager_declared) / sizeof(manager_declared[0]); ++i) {
        if (nbt_settings_add(&manager_settings, manager_declared[i])) {
            abort();
        }
    }
}

/* NBT_SIM_APPS: the installed applications, `id` or `id|status` (running). */
static void sim_apps(void) {
    const char *list = getenv("NBT_SIM_APPS");
    char copy[APPS_MAX * 100];
    char *next, *entry, *bar;
    if (!list || !*list || strlen(list) >= sizeof(copy)) {
        snprintf(statuses[1], sizeof(statuses[1]), "Hello v1");
        return;
    }
    strcpy(copy, list);
    app_count = 0;
    for (next = copy; (entry = strsep(&next, ",")) && app_count < APPS_MAX;) {
        if (!*entry) {
            continue;
        }
        bar = strchr(entry, '|');
        if (bar) {
            *bar = 0;
            snprintf(statuses[app_count], sizeof(statuses[app_count]), "%s", bar + 1);
        }
        snprintf(apps[app_count], sizeof(apps[app_count]), "%s", entry);
        w.running[app_count] = bar != NULL;
        w.autostart[app_count] = 0;
        ++app_count;
    }
}

static int app_index(const char *name) {
    int i;
    for (i = 0; i < app_count; ++i) {
        if (!strcmp(apps[i], name)) {
            return i;
        }
    }
    return -1;
}

static nbt_settings *settings_of(const char *name) {
    if (!strcmp(name, "manager")) {
        return &manager_settings;
    }
    return app_index(name) >= 0 ? &settings[app_index(name)] : NULL;
}

static void sim_status(nbt::gui::UiController &ui) {
    nbt::gui::StatusFacts &f = ui.facts;
    nbt::gui::textf(f.keys, sizeof(f.keys), nbt::gui::T_KEYS,
                    nbt::gui::text(nbt::gui::T_KEYS_KEPT));
    nbt::gui::textf(f.controller, sizeof(f.controller), nbt::gui::T_CONTROLLER,
                    nbt::gui::text(nbt::gui::T_CONTROLLER_MOST));
    nbt::gui::textf(f.pad, sizeof(f.pad), nbt::gui::T_PAD_NONE);
}

/* The language setting and iDrive's language, from the environment. */
static void sim_language(nbt::gui::UiController &ui) {
    const char *setting = getenv("NBT_LANGUAGE"), *car = getenv("NBT_SIM_CAR_LANGUAGE");
    nbt::model::Language language = nbt::model::LangEn;
    if (setting && !nbt::model::languageSettingParse(setting, ui.languageChoice)) {
        fprintf(stderr, "NBT_LANGUAGE is one of auto, en, fr, de, it, es, zh, ja, "
                        "cs, pl, pt, ru, ko, zh-TW\n");
    }
    ui.carLanguage = car && nbt::model::languageFromCar(static_cast<unsigned>(atoi(car)), language)
                         ? language
                         : -1;
    ui.applyLanguage();
    sim_status(ui);
}

/* The Theme setting `value` (NULL: NBT_THEME) and the car's make, shown at once. */
static void sim_theme(const char *value) {
    const char *setting = value ? value : getenv("NBT_THEME");
    int choice = nbt::model::kThemeAuto, car = -1;
    if (setting && !nbt::model::themeSettingParse(setting, choice)) {
        fprintf(stderr, "NBT_THEME is one of auto, bmw, mini, supra\n");
    }
    if (getenv("NBT_SIM_CAR_MAKE") &&
        !nbt::model::themeSettingParse(getenv("NBT_SIM_CAR_MAKE"), car)) {
        car = -1;
    }
    const int index = nbt_settings_find(&manager_settings, "theme");
    if (index >= 0) {
        strcpy(manager_settings.items[index].value, nbt::model::themeSettingCode(choice));
    }
    nbt::gui::setCurrentCarTheme(car);
    nbt::gui::setCurrentTheme(nbt::model::themeEffective(choice, car));
}

/* The banner's version: NBT_SIM_VERSION, or "sim". */
static const char *sim_version(void) {
    const char *value = getenv("NBT_SIM_VERSION");
    return value && *value ? value : "sim";
}

/* A fixed review digest (NBT_SIM_DIGEST, 64 hex digits) for repeatable captures. */
static bool fixed_digest(char *out) {
    const char *value = getenv("NBT_SIM_DIGEST");
    if (!value || strlen(value) != 64 || strspn(value, "0123456789abcdef") != 64) {
        return false;
    }
    memcpy(out, value, 65);
    return true;
}

static void random_hex(char *out, size_t bytes) {
    unsigned char raw[32];
    size_t i;
    if (bytes > sizeof(raw) || nbt_random(raw, bytes)) {
        memset(raw, 0x5a, sizeof(raw));
    }
    for (i = 0; i < bytes; ++i) {
        sprintf(out + 2 * i, "%02x", raw[i]);
    }
}

/* Settings > Files for media-player (capability `files`): its files, and a USB
 * stick whose scan takes a second and whose import takes two. */
static struct {
    char names[24][40];
    unsigned count;
    int phase; /* 0 idle, 1 scanning, 2 scanned, 3 importing, 4 imported */
    uint64_t since;
    int which; /* -1 all */
} sim_files = {{"Morning drive.mp3", "Podcast 12.mp3"}, 2, 0, 0, -1};
static const char *const sim_stick[] = {"Album 1 - Track 01.mp3", "Album 1 - Track 02.mp3",
                                        "Evening.flac"};

static bool sim_stored(const char *name) {
    for (unsigned i = 0; i < sim_files.count; ++i) {
        if (!strcmp(sim_files.names[i], name)) {
            return true;
        }
    }
    return false;
}

static void sim_files_command(const char *command, char *reply, size_t size, uint64_t now) {
    char verb[16] = "", app[49] = "", arg[16] = "";
    size_t used;
    if (sscanf(command + 6, "%15s %48s %15s", verb, app, arg) < 2) {
        snprintf(reply, size, "ERR invalid-command");
        return;
    }
    if (strcmp(verb, "DELETE") && strcmp(verb, "SCAN") && strcmp(verb, "USB") &&
        strcmp(verb, "IMPORT")) { // FILES <app> first|next
        used = (size_t)snprintf(reply, size, "FILES\t%u\t%u\t1073741824\t9000000000\t0",
                                sim_files.count, sim_files.count * 4500000u);
        for (unsigned i = 0; i < sim_files.count && used < size; ++i) {
            used +=
                (size_t)snprintf(reply + used, size - used, "\t%s\t4500000", sim_files.names[i]);
        }
        return;
    }
    if (!strcmp(verb, "DELETE")) {
        const unsigned i = (unsigned)atoi(arg);
        if (i < sim_files.count) {
            memmove(sim_files.names[i], sim_files.names[i + 1],
                    (sim_files.count - i - 1) * sizeof(sim_files.names[0]));
            --sim_files.count;
        }
        snprintf(reply, size, "OK");
        return;
    }
    if (!strcmp(verb, "SCAN") || !strcmp(verb, "IMPORT")) {
        sim_files.phase = verb[0] == 'S' ? 1 : 3;
        sim_files.since = now;
        sim_files.which = strcmp(arg, "all") ? atoi(arg) : -1;
        snprintf(reply, size, "OK");
        return;
    }
    if ((sim_files.phase == 1 || sim_files.phase == 3) && now - sim_files.since > 2000) {
        for (int i = 0; sim_files.phase == 3 && i < 3; ++i) {
            if ((sim_files.which < 0 || sim_files.which == i) && !sim_stored(sim_stick[i]) &&
                sim_files.count < 24) {
                snprintf(sim_files.names[sim_files.count++], 40, "%s", sim_stick[i]);
            }
        }
        ++sim_files.phase;
    }
    static const char *const phases[] = {"idle", "scanning", "scanned", "importing", "imported"};
    const uint64_t elapsed = now - sim_files.since;
    used = (size_t)snprintf(
        reply, size, "USB\t%s\t-\t%d\t%d\t%u\t%d", phases[sim_files.phase],
        sim_files.phase == 3 ? (int)(elapsed / 700) : 0, sim_files.which < 0 ? 3 : 1,
        sim_files.phase == 3 ? (unsigned)(elapsed / 20) : 0, sim_files.phase == 1 ? 0 : 3);
    for (int i = 0; sim_files.phase != 1 && i < 3 && used < size; ++i) {
        used +=
            (size_t)snprintf(reply + used, size - used, "\t%s\t%u\t%d", sim_stick[i],
                             3200000u + 900000u * (unsigned)i, sim_stored(sim_stick[i]) ? 1 : 0);
    }
}

static void worker(const char *command, char *reply, size_t size, uint64_t now) {
    if (!strncmp(command, "FILES ", 6)) {
        sim_files_command(command, reply, size, now);
        return;
    }
    if (w.stopping >= 0 && now - w.stop_ms > 1500) {
        w.running[w.stopping] = 0;
        w.stopping = -1;
        snprintf(w.message, sizeof(w.message), "Application stopped");
    }
    if (w.state == 7 && now - w.since_ms >= receive_ms()) { /* the upload is in: its review */
        w.state = 2;
    }
    if (!strcmp(command, "LIST")) {
        size_t used = (size_t)snprintf(reply, size, "APPS\t%d", app_count);
        for (int i = 0; i < app_count && used < size; ++i) {
            used += (size_t)snprintf(reply + used, size - used, "\t%s", apps[i]);
        }
    } else if (!strcmp(command, "SERVICES")) {
        snprintf(reply, size, "SERVICES\t0");
    } else if (!strcmp(command, "RUNNING status")) {
        int i, count = 0;
        size_t used;
        for (i = 0; i < app_count; ++i) {
            count += w.running[i];
        }
        used = (size_t)snprintf(reply, size, "RUNNING\t%d", count);
        for (i = 0; i < app_count && used < size; ++i) {
            if (w.running[i]) {
                used += (size_t)snprintf(reply + used, size - used, "\t%s%s%s", apps[i],
                                         statuses[i][0] ? "|" : "", statuses[i]);
            }
        }
    } else if (!strncmp(command, "SESSION ", 8)) {
        w.app[0] = 0;
        w.state = 1;
        w.since_ms = now;
        snprintf(reply, size, "SESSION\t172.16.222.1:8080\tDIRECT-03-DEMO\tdevelopment-only");
    } else if (!strcmp(command, "PHONE OPEN")) {
        pairing = true;
        snprintf(reply, size, "OK");
    } else if (!strcmp(command, "PHONE STATUS")) {
        snprintf(reply, size, "%s\tlink=wifi",
                 phonePending ? "PHONE\tpair\t0123456789abcdef0123456789abcdef\tDemo phone\t123456"
                              : "PHONE\tnone");
    } else if (!strncmp(command, "PHONE YES ", 10) || !strncmp(command, "PHONE NO ", 9)) {
        phonePending = pairing = false;
        snprintf(reply, size, command[6] == 'Y' ? "OK paired" : "OK cancelled");
    } else if (!strcmp(command, "PHONE LIST")) {
        snprintf(reply, size, "PHONES\t0");
    } else if (!strcmp(command, "STATUS")) {
        if (w.state == 3 && now - w.since_ms > 4000) {
            w.state = 4;
            ++w.installed;
        }
        switch (w.state) {
        case 1:
        case 6:
            snprintf(reply, size, "STATUS\t%d\t-\t-\t-\t0\t-\tReady for upload", w.state);
            break;
        case 2:
        case 3:
            snprintf(reply, size, "STATUS\t%d\t%s\tv%u\tv%u\t%u\t%s\t%s", w.state, w.app,
                     w.installed, w.installed + 1, w.installed + 1, w.digest,
                     w.state == 2              ? "Package verified; approve in iDrive"
                     : now - w.since_ms < 1500 ? "Installing update"
                                               : "Checking application health");
            break;
        case 4:
            snprintf(reply, size, "STATUS\t4\t%s\tv%u\t-\t0\t-\tUpdate installed", w.app,
                     w.installed);
            break;
        case 7: /* named once the start of the file is in */
            if ((now - w.since_ms) * 10 < receive_ms()) {
                snprintf(reply, size, "STATUS\t7\t-\t-\t-\t0\t-\tReceiving the package");
            } else {
                snprintf(reply, size, "STATUS\t7\t%s\tv%u\tv%u\t0\t-\tReceiving the package", w.app,
                         w.installed, w.installed + 1);
            }
            break;
        default:
            snprintf(reply, size, "STATUS\t0\t-\t-\t-\t0\t-\t%s", w.message);
            break;
        }
    } else if (!strcmp(command, "PROGRESS")) {
        /* The 4 s install: Decompress 1 s, Move 0.5 s, Test 2.5 s. */
        const uint64_t t = w.state == 3 ? now - w.since_ms : 0;
        if (w.state == 7) {
            snprintf(reply, size, "PROGRESS\t1\t%u",
                     (unsigned)((now - w.since_ms) * 100 / receive_ms()));
            return;
        }
        const unsigned step = w.state != 3 ? 0 : t < 1000 ? 2 : t < 1500 ? 3 : 4;
        const unsigned percent = step == 2   ? (unsigned)(t / 10)
                                 : step == 3 ? (unsigned)((t - 1000) / 5)
                                 : step == 4 ? (unsigned)((t - 1500) / 25)
                                             : 0;
        snprintf(reply, size, "PROGRESS\t%u\t%u", step, percent > 100 ? 100 : percent);
    } else if (!strncmp(command, "APPROVE ", 8)) {
        w.state = 3;
        w.since_ms = now;
        snprintf(reply, size, "OK installing");
    } else if (!strcmp(command, "CANCEL")) {
        w.state = 0;
        pairing = phonePending = false;
        snprintf(reply, size, "OK");
    } else if (!strncmp(command, "SETTINGS ", 9)) {
        char app[49];
        const nbt_settings *list;
        size_t used, i;
        if (sscanf(command + 9, "%48s", app) != 1 || !(list = settings_of(app))) {
            snprintf(reply, size, "ERR settings");
            return;
        }
        const int index = app_index(app);
        const int autostart = index >= 0 ? w.autostart[index] : 0;
        used = (size_t)snprintf(reply, size, "SETTINGS\t%u\t%s%s", (unsigned)list->count,
                                !strcmp(app, "test")           ? "live"
                                : !strcmp(app, "media-player") ? "restart+files"
                                                               : "restart",
                                autostart == 2   ? "+autostart-paused"
                                : autostart == 1 ? "+autostart"
                                                 : "");
        for (i = 0; i < list->count && used + 1 < size; ++i) {
            int n;
            reply[used++] = '\t';
            n = nbt_setting_format(&list->items[i], reply + used, size - used);
            if (n < 0) {
                break;
            }
            used += (size_t)n;
        }
    } else if (!strncmp(command, "AUTOSTART ", 10)) {
        char app[49], mode[4];
        const int index = sscanf(command + 10, "%48s %3s", app, mode) == 2 ? app_index(app) : -1;
        if (index < 0 || (strcmp(mode, "on") && strcmp(mode, "off"))) {
            snprintf(reply, size, "ERR invalid-command");
            return;
        }
        /* Switching does not clear the pause: only a start by hand does. */
        w.autostart[index] = !strcmp(mode, "off") ? 0 : w.autostart[index] == 2 ? 2 : 1;
        snprintf(reply, size, "OK");
    } else if (!strncmp(command, "SET ", 4)) {
        char app[49], key[17], value[13];
        nbt_settings *list = NULL;
        int setting = -1, choice = 0;
        if (sscanf(command + 4, "%48s %16s %12s", app, key, value) == 3) {
            list = settings_of(app);
            if (!strcmp(app, "manager") && !strcmp(key, "language")) {
                snprintf(reply, size, "%s",
                         nbt::model::languageSettingParse(value, choice) ? "OK" : "ERR settings");
                return;
            }
        }
        if (list) {
            setting = nbt_settings_find(list, key);
        }
        if (setting >= 0 && nbt_setting_allows(&list->items[setting], value)) {
            strcpy(list->items[setting].value, value);
            if (list == &manager_settings && !strcmp(key, "theme")) {
                sim_theme(value);
            } else if (list == &manager_settings && !strcmp(key, "motion")) {
                nbt::ui::set_motion(!strcmp(value, "on"));
            }
            snprintf(reply, size, "OK");
        } else {
            snprintf(reply, size, "ERR settings");
        }
    } else if (!strncmp(command, "START ", 6) && app_index(command + 6) >= 0) {
        int index = app_index(command + 6);
        if (w.autostart[index] == 2) {
            w.autostart[index] = 1; /* a start by hand resumes automatic starts */
        }
        if (w.running[index] && !strcmp(apps[index], "media-player")) {
            snprintf(reply, size, "ERR running");
        } else {
            w.running[index] = 1;
            w.started = 1 + index;
            w.started_ms = now;
            snprintf(reply, size, start_ms() ? "OK screen" : "OK");
        }
    } else if (!strncmp(command, "SELFTEST ", 9)) {
        /* Settings > Self test (docs/self-test.md): no bundled application
         * runs here, so no question either; a report to show the screens. */
        static bool reported = false;
        static const char kReport[] =
            "SELFTEST\t18\t1\t2\tmodule.controller|f|no turn in 15 s"
            "\tmodule.diag|s|no gateway\tmodule.cardata|s|no value in 5 s";
        if (!strcmp(command + 9, "PREPARE")) {
            snprintf(reply, size, "SELFTEST\tready\t");
        } else if (!strncmp(command + 9, "REPORT ", 7)) {
            reported = true;
            snprintf(reply, size, "%s", kReport);
        } else {
            snprintf(reply, size, "%s", reported ? kReport : "SELFTEST\tnone");
        }
    } else if (!strncmp(command, "STOP ", 5) && app_index(command + 5) >= 0) {
        w.stopping = app_index(command + 5);
        w.stop_ms = now;
        snprintf(w.message, sizeof(w.message), "Stopping application");
        snprintf(reply, size, "OK");
    } else {
        snprintf(reply, size, "ERR invalid-command");
    }
}

static void phone(void) {
    if (pairing) {
        phonePending = true;
    } else if (w.state == 1 || w.state == 0) {
        w.state = receive_ms() ? 7 : 2;
        const nbt::core::Result<uint64_t> at = nbt::core::monotonicMs();
        w.since_ms = at.ok() ? at.value() : 0;
        if (!fixed_digest(w.digest)) {
            random_hex(w.digest, 32);
        }
        const char *upload = getenv("NBT_SIM_UPLOAD");
        snprintf(w.app, sizeof(w.app), "%s", upload && *upload ? upload : "test");
    }
}

static int render(const nbt::gui::UiController &ui, nbt::gui::Frame &frame,
                  const nbt::gui::UiView &view) {
    nbt::ui::QrCode qr;
    char link[160] = {0};
    const bool withQr = view.screen == nbt::gui::Pairing &&
                        ui.pairingLink(nbt::core::Span<char>(link, sizeof(link))).ok() &&
                        qr.encode(reinterpret_cast<const unsigned char *>(link), strlen(link), -1);
    nbt::gui::UiRenderer renderer;
    return renderer.render(view, withQr ? &qr : NULL, frame).ok() ? 0 : -1;
}

/* Nearest-neighbour upscale; the frame's 0xAARRGGBB words match a 24-bit X visual. */
static void blit(const unsigned char *pixels, XImage *image, int scale) {
    int x, y;
    for (y = 0; y < H * scale; ++y) {
        for (x = 0; x < W * scale; ++x) {
            uint32_t value;
            memcpy(&value, pixels + ((size_t)(y / scale) * (size_t)W + (size_t)(x / scale)) * 4,
                   sizeof(value));
            XPutPixel(image, x, y, value & 0xffffffu);
        }
    }
}

int main(int argc, char **argv) {
    int frameW = 0, frameH = 0;
    if (getenv("NBT_SIM_FRAME") &&
        sscanf(getenv("NBT_SIM_FRAME"), "%dx%d", &frameW, &frameH) == 2 && frameW >= 640 &&
        frameW <= 1920 && frameH >= 240 && frameH <= 720) {
        W = frameW;
        H = frameH;
    }
    const size_t pixelBytes = static_cast<size_t>(W) * static_cast<size_t>(H) * 4u;
    unsigned char *pixels = static_cast<unsigned char *>(calloc(pixelBytes, 1));
    if (!pixels) {
        return 1;
    }
    nbt::gui::Frame frame = {pixels, pixelBytes, static_cast<size_t>(W), static_cast<size_t>(H),
                             static_cast<size_t>(W) * 4u};
    int scale = argc > 1 ? atoi(argv[1]) : 1, screen, dirty = 1, running = 1, select_down = 0;
    bool optionDown = false;
    int showing = -1; /* the application on screen instead of the manager */
    Display *display;
    Window window;
    XImage *image;
    Atom close_atom;
    GC gc;
    nbt::gui::UiController ui;
    nbt::gui::UiView view = nbt::gui::UiView(), shown = nbt::gui::UiView();
    struct sigaction action;
    if (scale < 1 || scale > 4) {
        scale = 1;
    }
    /* Ctrl+C in the terminal: leave the loop and close the window cleanly. */
    memset(&action, 0, sizeof(action));
    action.sa_handler = on_signal;
    sigemptyset(&action.sa_mask);
    sigaction(SIGINT, &action, NULL);
    sigaction(SIGTERM, &action, NULL);
    if (!(display = XOpenDisplay(NULL))) {
        fprintf(stderr, "cannot open X display\n");
        return 1;
    }
    screen = DefaultScreen(display);
    if (DefaultDepth(display, screen) < 24) {
        fprintf(stderr, "needs a 24-bit display\n");
        return 1;
    }
    window = XCreateSimpleWindow(display, RootWindow(display, screen), 0, 0, (unsigned)(W * scale),
                                 (unsigned)(H * scale), 0, 0, 0);
    XStoreName(display, window, "NBT Manager simulator");
    XSelectInput(display, window,
                 ExposureMask | KeyPressMask | KeyReleaseMask | ButtonPressMask |
                     ButtonReleaseMask);
    /* Held keys repeat presses only, without synthetic releases. */
    XkbSetDetectableAutoRepeat(display, True, NULL);
    close_atom = XInternAtom(display, "WM_DELETE_WINDOW", False);
    XSetWMProtocols(display, window, &close_atom, 1);
    XMapWindow(display, window);
    gc = DefaultGC(display, screen);
    const size_t imageBytes = static_cast<size_t>(W) * static_cast<size_t>(H) * 4u *
                              static_cast<size_t>(scale) * static_cast<size_t>(scale);
    image = XCreateImage(display, DefaultVisual(display, screen),
                         (unsigned)DefaultDepth(display, screen), ZPixmap, 0,
                         static_cast<char *>(malloc(imageBytes)), (unsigned)(W * scale),
                         (unsigned)(H * scale), 32, 0);
    if (!image || !image->data || !ui.init("uap0", 8080).ok()) {
        return 1;
    }
    ui.appMenu.start(getenv("NBT_SIM_ROOT"));
    sim_apps();
    declare();
    ui.setVersion(sim_version());
    sim_language(ui);
    sim_theme(NULL);
    puts("Up/Down or wheel: move   Enter/click: select (hold: reorder)   O: app settings (hold: "
         "stop)\nBackspace/Esc: back   M: MENU\n"
         "U: phone requests pairing, or uploads a package   Q/Ctrl+C: quit");
    while (running && !interrupted) {
        nbt::gui::Request request;
        char reply[nbt::gui::kReplyMax];
        fd_set readers;
        struct timeval wait = {0, 16000}; /* a frame: what moves is smooth */
        const nbt::core::Result<uint64_t> nowResult = nbt::core::monotonicMs();
        if (!nowResult.get()) {
            break;
        }
        const uint64_t now = nowResult.value();
        while (showing < 0 && ui.nextRequest(now, request) == 1) {
            worker(request.command, reply, sizeof(reply), now);
            ui.reply(reply, now);
            dirty = 1;
        }
        while (XPending(display)) {
            XEvent event;
            XNextEvent(display, &event);
            if (event.type == Expose) {
                dirty = 1;
            } else if (event.type == ClientMessage && (Atom)event.xclient.data.l[0] == close_atom) {
                running = 0;
            } else if (showing >= 0) {
                /* The test application: BACK or MENU ends it. */
                KeySym key = event.type == KeyPress ? XLookupKeysym(&event.xkey, 0) : NoSymbol;
                if ((event.type == KeyPress &&
                     (key == XK_BackSpace || key == XK_Escape || key == XK_Left ||
                      (key == XK_m && !(event.xkey.state & ControlMask)))) ||
                    (event.type == ButtonPress && event.xbutton.button == Button3)) {
                    printf("%s exited; opening the manager again.\n", apps[showing]);
                    w.running[showing] = 0;
                    showing = -1;
                } else if (key == XK_q || (key == XK_c && (event.xkey.state & ControlMask))) {
                    running = 0;
                }
                dirty = 1;
            } else if (event.type == ButtonPress) {
                if (event.xbutton.button == Button4) {
                    ui.press(nbt::gui::KeyUp);
                } else if (event.xbutton.button == Button5) {
                    ui.press(nbt::gui::KeyDown);
                } else if (event.xbutton.button == Button1) {
                    if (ui.screen == nbt::gui::Apps && !view.modal.shown) {
                        const int item = nbt::gui::UiRenderer::itemAt(event.xbutton.x / scale,
                                                                      event.xbutton.y / scale);
                        if (item >= 0) {
                            if (ui.appMenu.picked()) {
                                (void)ui.appMenu.tap(ui, static_cast<size_t>(item), false);
                            } else {
                                ui.focus = static_cast<size_t>(item);
                                ui.press(nbt::gui::KeySelect);
                            }
                        }
                    } else {
                        ui.press(nbt::gui::KeySelect);
                    }
                } else if (event.xbutton.button == Button3) {
                    ui.press(nbt::gui::KeyBack);
                }
                dirty = 1;
            } else if (event.type == ButtonRelease) {
                if (event.xbutton.button == Button1) {
                    ui.release(nbt::gui::KeySelect);
                }
                dirty = 1;
            } else if (event.type == KeyRelease) {
                KeySym key = XLookupKeysym(&event.xkey, 0);
                if ((key == XK_Return || key == XK_KP_Enter || key == XK_space) && select_down) {
                    select_down = 0;
                    ui.release(nbt::gui::KeySelect);
                }
                if (key == XK_o && optionDown) {
                    optionDown = false;
                    ui.release(nbt::gui::KeyOption);
                }
                dirty = 1;
            } else if (event.type == KeyPress) {
                KeySym key = XLookupKeysym(&event.xkey, 0);
                if (key == XK_Up) {
                    ui.press(nbt::gui::KeyUp);
                } else if (key == XK_Down) {
                    ui.press(nbt::gui::KeyDown);
                } else if (key == XK_Return || key == XK_KP_Enter || key == XK_space) {
                    if (!select_down) {
                        ui.press(nbt::gui::KeySelect); /* ignore auto-repeat */
                    }
                    select_down = 1;
                } else if (key == XK_BackSpace || key == XK_Escape || key == XK_Left) {
                    ui.press(nbt::gui::KeyBack);
                } else if (key == XK_m && !(event.xkey.state & ControlMask)) {
                    ui.home();
                } else if (key == XK_o) { /* the controller's OPTION */
                    if (!optionDown) {
                        ui.press(nbt::gui::KeyOption);
                        optionDown = true;
                    }
                } else if (key == XK_u) {
                    phone();
                } else if (key == XK_q || (key == XK_c && (event.xkey.state & ControlMask))) {
                    running = 0;
                }
                dirty = 1;
            }
        }
        const bool started = w.started && now - w.started_ms >= start_ms();
        if (ui.wantsExit() || started) {
            /* A started application takes the screen and the manager closes;
             * here the manager simply opens again. */
            if (!started) {
                break;
            }
            if (!strcmp(apps[w.started - 1], "test")) {
                showing = w.started - 1;
                printf("test started; Backspace/Esc (BACK) or M ends it.\n");
            } else {
                puts("Manager closed: the started application has the screen. Opening it again.");
            }
            w.started = 0;
            if (!ui.init("uap0", 8080).ok()) {
                break;
            }
            ui.setVersion(sim_version());
            dirty = 1;
            continue;
        }
        if (showing >= 0) {
            /* The test application's own drawing, with its settings. */
            char version[8];
            const nbt_settings *list = &settings[showing];
            int index = nbt_settings_find(list, "background");
            snprintf(version, sizeof(version), "v%u", w.installed);
            if (dirty) {
                if (!frame
                         .hello(version, index >= 0 ? list->items[index].value : NULL,
                                "BACK TO EXIT")
                         .ok()) {
                    break;
                }
                blit(pixels, image, scale);
                XPutImage(display, window, gc, image, 0, 0, 0, 0, (unsigned)(W * scale),
                          (unsigned)(H * scale));
                XFlush(display);
                dirty = 0;
            }
            FD_ZERO(&readers);
            FD_SET(ConnectionNumber(display), &readers);
            if (select(ConnectionNumber(display) + 1, &readers, NULL, NULL, &wait) < 0 &&
                errno != EINTR) {
                break;
            }
            continue;
        }
        nbt::gui::shortcutStartPoll(ui, now, "/nonexistent"); // a start's wait: its clock
        sim_status(ui);
        if (!ui.view(view).ok()) {
            break;
        }
        nbt::gui::UiRenderer::prepare(view, now);
        if (view != shown) {
            shown = view;
            dirty = 1;
        }
        if (dirty) {
            if (render(ui, frame, view)) {
                fprintf(stderr, "render failed\n");
                break;
            }
            blit(pixels, image, scale);
            XPutImage(display, window, gc, image, 0, 0, 0, 0, (unsigned)(W * scale),
                      (unsigned)(H * scale));
            XFlush(display);
            dirty = 0;
        }
        FD_ZERO(&readers);
        FD_SET(ConnectionNumber(display), &readers);
        if (select(ConnectionNumber(display) + 1, &readers, NULL, NULL, &wait) < 0 &&
            errno != EINTR) {
            break;
        }
    }
    XDestroyImage(image);
    XCloseDisplay(display);
    return 0;
}
