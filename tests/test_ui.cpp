// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/capture_watch.hpp"
#include "nbt/gui/files_ui.hpp"
#include "nbt/gui/gamepad_input.hpp"
#include "nbt/gui/reply_parser.hpp"
#include "nbt/gui/settings_sections.hpp"
#include "nbt/gui/setup_ui.hpp"
#include "nbt/gui/shortcut_record.hpp"
#include "nbt/gui/shortcut_ui.hpp"
#include "nbt/gui/theme.hpp"
#include "nbt/gui/ui_controller.hpp"
#include "nbt/gui/ui_renderer.hpp"
#include "nbt/install_progress.h"
#include "nbt/platform/unit.hpp"
#include "nbt/ui/art.hpp"
#include "nbt/ui/draw.hpp"
#include "nbt/ui/fonts.hpp"

using nbt::gui::Frame;
using nbt::gui::Key;
using nbt::gui::Modal;
using nbt::gui::Request;
using nbt::gui::Screen;
using nbt::gui::UiController;
using nbt::gui::UiRenderer;
using nbt::gui::UiView;
using nbt::gui::WorkerStatus;
using nbt::ui::QrCode;

static int initUi(UiController *ui, const char *interfaceName, unsigned port) {
    return ui && ui->init(interfaceName, port).ok() ? 0 : -1;
}
static int nextRequest(UiController *ui, uint64_t now, char *command, size_t size,
                       unsigned *timeout) {
    if (!ui || !command || !timeout || size < 5) {
        return -1;
    }
    Request request;
    int result;
    unsigned background = 0;
    for (;;) {
        result = ui->nextRequest(now, request);
        if (result != 1) {
            break;
        }
        // This legacy UI fixture has no remote phone. Answer background phone
        // queries while individual tests drive their own lifecycle replies.
        if (!strcmp(request.command, "PHONE STATUS")) {
            ui->reply("PHONE\tnone", now);
        } else if (!strcmp(request.command, "SETUP")) {
            ui->reply("SETUP\tcurrent", now);
        } else if (!strcmp(request.command, "STATUS") &&
                   ((ui->screen == nbt::gui::Apps || ui->screen == nbt::gui::Settings ||
                     ui->screen == nbt::gui::Choice) &&
                    !ui->stopping)) {
            ui->reply("STATUS\t0\t-\t-\t-\t0\t-\tIdle", now);
        } else {
            break;
        }
        if (++background == 3) {
            ui->nextPollMs = now + nbt::gui::kPollMs;
            return 0;
        }
    }
    if (result == 1 && strlen(request.command) < size) {
        strcpy(command, request.command);
        *timeout = request.timeoutMs;
        return 1;
    }
    return result == 1 ? -1 : result;
}
static int replyUi(UiController *ui, const char *reply, uint64_t now) {
    if (!ui) {
        return -1;
    }
    const int result = ui->reply(reply, now);
    while (!result && (ui->queued == nbt::gui::R_PHONE_STATUS || ui->queued == nbt::gui::R_SETUP ||
                       (ui->queued == nbt::gui::R_STATUS && ui->screen == nbt::gui::Apps))) {
        Request background;
        if (ui->nextRequest(now, background) != 1) {
            return -1;
        }
        if (ui->reply(!strcmp(background.command, "PHONE STATUS") ? "PHONE\tnone"
                      : !strcmp(background.command, "SETUP")      ? "SETUP\tcurrent"
                                                             : "STATUS\t0\t-\t-\t-\t0\t-\tIdle",
                      now)) {
            return -1;
        }
    }
    return result;
}
static int pressUi(UiController *ui, Key key) {
    return ui ? ui->press(key) : -1;
}
static int releaseUi(UiController *ui, Key key) {
    return ui ? ui->release(key) : 0;
}
static int viewGet(const UiController *ui, UiView *view) {
    return ui && view && ui->view(*view).ok() ? 0 : -1;
}
static int pairingLink(const UiController *ui, char *output, size_t size) {
    return ui && ui->pairingLink(nbt::core::Span<char>(output, size)).ok() ? 0 : -1;
}
static int renderUi(const UiView *view, const QrCode *qr, Frame *frame) {
    UiRenderer renderer;
    return view && frame && renderer.render(*view, qr, *frame).ok() ? 0 : -1;
}
static void setVersion(UiController *ui, const char *version) {
    if (ui) {
        ui->setVersion(version);
    }
}
static void setNotice(UiController *ui, const char *notice) {
    if (ui) {
        ui->setNotice(notice);
    }
}
static bool wantsExit(const UiController *ui) {
    return !ui || ui->wantsExit();
}
static bool installing(const UiController *ui) {
    return ui && ui->installing();
}
static int home(UiController *ui) {
    return ui ? ui->home() : 0;
}
static void requestFailed(UiController *ui) {
    if (ui) {
        ui->requestFailed();
    }
}
static int encodeQr(QrCode &qr, const unsigned char *data, size_t size, int mask) {
    return qr.encode(data, size, mask) ? 0 : -1;
}

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        if (!(condition)) {                                                                        \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition);          \
            exit(1);                                                                               \
        }                                                                                          \
    } while (0)

#define DIGEST_A "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"
#define DIGEST_B "fedcba9876543210fedcba9876543210fedcba9876543210fedcba9876543210"
#define TOKEN "aa11aa11aa11aa11aa11aa11aa11aa11aa11aa11aa11aa11aa11aa11aa11aa11"

static uint64_t now = 1000;
/* What SERVICES answers in the background (exchange). */
static const char *services = "SERVICES\t0";
/* What HIDDEN, after a full list, answers there, and how often it was asked. */
static const char *hidden = "HIDDEN\t0";
static int hiddenAsked = 0;
/* What PROGRESS (the install screen's bars) and the main menu's STATUS answer there. */
static const char *progress = "PROGRESS\t0\t0";
static const char *menuStatus = "STATUS\t0\t-\t-\t-\t0\t-\tIdle";

/* Asserts the next command and answers it. */
static void exchange(UiController *ui, const char *expected, const char *reply) {
    char command[nbt::gui::kCommandMax];
    unsigned timeout = 0;
    const int requestResult = nextRequest(ui, now, command, sizeof(command), &timeout);
    if (requestResult != 1) {
        fprintf(stderr, "expected %s on %s, queued %d, outstanding %d\n", expected,
                nbt::gui::screenName(ui->screen), ui->queued, ui->outstanding);
    }
    CHECK(requestResult == 1);
    if (strcmp(command, expected)) {
        fprintf(stderr, "got '%s' want '%s'\n", command, expected);
        exit(1);
    }
    CHECK(timeout >= 5000);
    CHECK(replyUi(ui, reply, now) == 0);
    while (ui->queued == nbt::gui::R_PHONE_STATUS || ui->queued == nbt::gui::R_SERVICES ||
           ui->queued == nbt::gui::R_PROGRESS || ui->queued == nbt::gui::R_HIDDEN ||
           (ui->queued == nbt::gui::R_STATUS && ui->screen == nbt::gui::Apps)) {
        Request background;
        CHECK(ui->nextRequest(now, background) == 1);
        hiddenAsked += !strcmp(background.command, "HIDDEN");
        CHECK(ui->reply(!strcmp(background.command, "PHONE STATUS") ? "PHONE\tnone"
                        : !strcmp(background.command, "SERVICES")   ? services
                        : !strcmp(background.command, "HIDDEN")     ? hidden
                        : !strcmp(background.command, "PROGRESS")   ? progress
                                                                    : menuStatus,
                        now) == 0);
    }
}

static void exchange_reply(UiController *ui, const char *reply) {
    CHECK(replyUi(ui, reply, now) == 0);
    while (ui->queued == nbt::gui::R_PHONE_STATUS) {
        Request background;
        CHECK(ui->nextRequest(now, background) == 1);
        CHECK(ui->reply("PHONE\tnone", now) == 0);
    }
}

static void idle(UiController *ui) {
    char command[nbt::gui::kCommandMax];
    unsigned timeout = 0;
    const int requested = nextRequest(ui, now, command, sizeof(command), &timeout);
    if (requested) {
        fprintf(stderr, "idle: got '%s' on screen %d\n", command, static_cast<int>(ui->screen));
    }
    CHECK(requested == 0);
}

static void poll_status(UiController *ui, const char *reply) {
    now += nbt::gui::kPollMs;
    exchange(ui, "STATUS", reply);
}

static UiView view(const UiController *ui) {
    UiView v;
    CHECK(viewGet(ui, &v) == 0);
    return v;
}

static int view_contains(const UiController *ui, const char *needle) {
    UiView v = view(ui);
    size_t i;
    if (strstr(v.title, needle) || strstr(v.installName, needle) ||
        strstr(v.installVersion, needle)) {
        return 1;
    }
    for (i = 0; i < v.lineCount; ++i) {
        if (strstr(v.lines[i], needle)) {
            return 1;
        }
    }
    if (strstr(v.code, needle)) {
        return 1;
    }
    for (i = 0; i < v.itemCount; ++i) {
        if (strstr(v.items[i], needle)) {
            return 1;
        }
    }
    return v.modal.shown && (strstr(v.modal.title, needle) || strstr(v.modal.text, needle));
}

/* The view's lines as one text: a long line wraps onto the next. */
static bool lines_contain(const UiController *ui, const char *needle) {
    UiView v = view(ui);
    char all[nbt::gui::kLines * (nbt::gui::kTextMax + 1) + 1] = "";
    for (size_t i = 0; i < v.lineCount; ++i) {
        strcat(all, i ? " " : "");
        strcat(all, v.lines[i]);
    }
    return strstr(all, needle) != NULL;
}

static void press(UiController *ui, Key key, int expected) {
    const int actual = pressUi(ui, key);
    if (actual != expected) {
        fprintf(stderr,
                "press screen=%d key=%d focus=%zu queued=%d outstanding=%d actual=%d expected=%d\n",
                static_cast<int>(ui->screen), static_cast<int>(key), ui->focus, ui->queued,
                ui->outstanding, actual, expected);
    }
    CHECK(actual == expected);
}

#define MANAGER_SETTINGS                                                                           \
    "SETTINGS\t3\trestart\tdebug_log|Debug log|off|off,on\tinvert|Invert knob|off|off,on"          \
    "\trelease|Hand back controller|off|off,on"
#define TEST_SETTINGS "SETTINGS\t1\trestart\tbackground|Background color|blue|blue,red,green,black"

/* OPTION on the focused application: its settings are asked for. The clock
 * moves on as it did for the hold that opened them before (tests that follow
 * count on it). */
static void options(UiController *ui, const char *command, const char *reply) {
    press(ui, nbt::gui::KeyOption, 1);
    now += nbt::gui::kHoldMs;
    exchange(ui, command, reply);
}

/* Starts a controller and loads the main menu. */
static void loaded(UiController *ui, const char *apps, const char *running) {
    CHECK(initUi(ui, "lo", 0) == 0);
    exchange(ui, "LIST", apps);
    CHECK(ui->screen == nbt::gui::Loading);
    exchange(ui, "RUNNING status", running);
    CHECK(ui->screen == nbt::gui::Apps && ui->focus == 0);
}

/* Opens a session as the GUI does for Pair a phone. The main menu has no
 * session entry any more (dev50): a phone's upload opens the worker's session
 * by itself, and the GUI follows it through STATUS; these tests drive the same
 * waiting screen directly. */
static void open_session(UiController *ui, const char *command, const char *reply) {
    ui->queued = nbt::gui::R_SESSION;
    exchange(ui, command, reply);
}

/* The main menu's Settings: the manager's own settings. */
static void manager_settings(UiController *ui) {
    while (ui->focus < ui->appCount) {
        press(ui, nbt::gui::KeyDown, 1);
    }
    press(ui, nbt::gui::KeySelect, 1);
    exchange(ui, "SETTINGS manager live", MANAGER_SETTINGS);
    CHECK(ui->screen == nbt::gui::SettingsSections);
}

/* The manager's Settings open on their sections (settings_sections.hpp): the
 * section holding `entry` is opened, then the entry focused. */
static void open_entry(UiController *ui, nbt::gui::ManagerEntry entry) {
    if (ui->screen == nbt::gui::SettingsSections) {
        ui->focus = static_cast<size_t>(nbt::gui::settingsRowSection(*ui, ui->managerEntry(entry)));
        press(ui, nbt::gui::KeySelect, 1);
        CHECK(ui->screen == nbt::gui::Settings);
    }
    ui->focus = ui->managerEntry(entry);
}

/* Settings > Pair a phone: the session gives the Wi-Fi details, then the code. */
static void pair_from_settings(UiController *ui, const char *session_reply) {
    manager_settings(ui);
    open_entry(ui, nbt::gui::EntryPair);
    CHECK(!strcmp(view(ui).items[view(ui).focus], "Add phone"));
    press(ui, nbt::gui::KeySelect, 1);
    CHECK(ui->screen == nbt::gui::PairMethod);
    ui->focus = 1; // Wi-Fi
    press(ui, nbt::gui::KeySelect, 1);
    Request req;
    CHECK(ui->nextRequest(now, req) == 1 && !strcmp(req.command, "SESSION lo 0"));
    CHECK(req.timeoutMs >= 15000u);
    CHECK(ui->reply(session_reply, now) == 0);
}

static void verified_review(UiController *ui, const char *digest) {
    char reply[256];
    loaded(ui, "APPS\t2\tdemo\ttest", "RUNNING\t0");
    open_session(ui, "SESSION lo 0", "SESSION\t127.0.0.1:4567");
    CHECK(ui->screen == nbt::gui::Waiting && !ui->app[0]);
    /* Until the package names it, the session has no application. */
    exchange(ui, "STATUS", "STATUS\t1\t-\t-\t-\t0\t-\tReady for upload");
    idle(ui); /* polling waits for the interval */
    snprintf(reply, sizeof(reply),
             "STATUS\t2\ttest\tv1\tv2\t2\t%s\tPackage verified; approve in iDrive", digest);
    poll_status(ui, reply);
    CHECK(ui->screen == nbt::gui::Review && ui->focus == 0 && !strcmp(ui->app, "test"));
    CHECK(!ui->hasWifi());
}

static void test_main_menu_and_banner(void) {
    UiController ui;
    UiView v;
    CHECK(initUi(&ui, "lo", 0) == 0);
    v = view(&ui);
    CHECK(v.spinner && !v.busy && !strcmp(v.title, "NBT App Manager") &&
          view_contains(&ui, "Loading") && v.progress == -1);
    setVersion(&ui, "v1.2");
    CHECK(!strcmp(ui.version, "v1.2"));
    setVersion(&ui, "bad version");
    CHECK(!strcmp(ui.version, "dev"));
    setVersion(&ui, "abcdefghijklmnopqrstuvwx");
    CHECK(!strcmp(ui.version, "dev"));
    setVersion(&ui, "dev7");
    exchange(&ui, "LIST", "APPS\t3\tdemo\tnav\ttest");
    exchange(&ui, "RUNNING status", "RUNNING\t1\tnav");
    v = view(&ui);
    CHECK(!strcmp(v.title, "NBT App Manager dev7") && v.itemCount == 4);
    CHECK(!strcmp(v.items[0], "demo") && !strcmp(v.items[1], "nav  (running)") &&
          !strcmp(v.items[2], "test"));
    CHECK(!strcmp(v.items[3], "Settings") && !view_contains(&ui, "Install or update"));
    /* The manager's own actions are drawn apart from the applications. */
    CHECK(v.itemStyle[0] == nbt::gui::ItemEntry && v.itemStyle[2] == nbt::gui::ItemEntry);
    CHECK(v.itemStyle[3] == nbt::gui::ItemAction);
    CHECK(view_contains(&ui, "Push to start, hold to stop; OPTION for settings"));
    /* Settings opens the manager's own settings, under its own banner. */
    press(&ui, nbt::gui::KeyDown, 1);
    press(&ui, nbt::gui::KeyDown, 1);
    press(&ui, nbt::gui::KeyDown, 1);
    press(&ui, nbt::gui::KeyDown, 0);
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "SETTINGS manager live", MANAGER_SETTINGS);
    v = view(&ui);
    CHECK(ui.screen == nbt::gui::SettingsSections && !strcmp(v.title, "Settings") &&
          v.itemCount == 6 && !strcmp(v.items[0], "Display") && !strcmp(v.items[1], "Controller") &&
          !strcmp(v.items[2], "Sound") && !strcmp(v.items[3], "Pairing") &&
          !strcmp(v.items[4], "App shortcuts") && !strcmp(v.items[5], "Maintenance") &&
          v.itemStyle[0] == nbt::gui::ItemEntry && !view_contains(&ui, "Stop"));
    press(&ui, nbt::gui::KeySelect, 1); /* Display: Language */
    v = view(&ui);
    CHECK(!strcmp(v.title, "Display") && !strcmp(v.items[0], "Language") &&
          !strcmp(v.itemValue[0], "Automatic (English)") && v.itemStyle[0] == nbt::gui::ItemEntry);
    press(&ui, nbt::gui::KeyBack, 1);
    ui.focus = nbt::gui::SectionPhone;
    press(&ui, nbt::gui::KeySelect, 1);
    v = view(&ui);
    CHECK(!strcmp(v.items[0], "Add phone") && !strcmp(v.items[1], "Paired phones") &&
          v.itemStyle[0] == nbt::gui::ItemEntry);
    press(&ui, nbt::gui::KeyBack, 1);
    press(&ui, nbt::gui::KeyBack, 1);
    CHECK(ui.screen == nbt::gui::Apps && ui.focus == 3);
    exchange(&ui, "RUNNING status", "RUNNING\t0"); /* the running state is asked again */
    CHECK(!strcmp(view(&ui).items[1], "nav"));
    press(&ui, nbt::gui::KeyBack, 1);
    CHECK(wantsExit(&ui));
}

/* The average row of what `with` draws and `without` does not, -1 for nothing. */
static int drawnRow(const UiView &with, const UiView &without) {
    static unsigned char pixels[2][640 * 240 * 4];
    Frame frames[2];
    const UiView *views[2] = {&with, &without};
    for (int i = 0; i < 2; ++i) {
        frames[i].pixels = pixels[i];
        frames[i].width = 640;
        frames[i].height = 240;
        frames[i].stride = 640 * 4;
        frames[i].bytes = sizeof(pixels[i]);
        CHECK(renderUi(views[i], NULL, &frames[i]) == 0);
    }
    long rows = 0, count = 0;
    for (int at = 0; at < 640 * 240; ++at) {
        const unsigned char *a = pixels[0] + at * 4, *b = pixels[1] + at * 4;
        const bool green = a[1] > a[2] + 40; // the moved dot (ui::draw::kLive)
        if (green && memcmp(a, b, 3)) {
            rows += at / 640;
            ++count;
        }
    }
    return count ? static_cast<int>(rows / count) : -1;
}

/* The gamepad test's dots go where the sticks go: up is up (they were upside
 * down until 0.60.4, the numbers beside them right). */
static void test_gamepad_dots(void) {
    UiController ui;
    loaded(&ui, "APPS\t1\tdemo", "RUNNING\t0");
    strcpy(ui.facts.pad, "Gamepad: DualShock 4 (054c:09cc)");
    ui.facts.padFamily = nbt::gamepad::DualShock4;
    ui.facts.padState.connected = 1;
    ui.go(nbt::gui::GamepadTest);
    const UiView still = view(&ui);
    CHECK(still.padConnected && !still.padLy && !still.padRy);
    ui.facts.padState.ly = ui.facts.padState.ry = 32767; // up (nbt/gamepad_wire.h)
    const UiView up = view(&ui);
    ui.facts.padState.ly = ui.facts.padState.ry = -32768;
    const UiView down = view(&ui);
    CHECK(up.padLy == 100 && up.padRy == 100 && down.padLy == -100 && down.padRy == -100);
    UiView left = still, right = still;
    left.padLy = right.padRy = 100;
    const int top = drawnRow(up, still), bottom = drawnRow(down, still);
    CHECK(top >= 0 && bottom >= 0 && top + 10 < bottom);
    CHECK(abs(drawnRow(left, still) - top) <= 1 && abs(drawnRow(right, still) - top) <= 1);
}

/* Settings > Status shows what the session gathered; its gamepad test shows
 * the pad's buttons, sticks and triggers and leaves on BACK only. */
static void test_status_page(void) {
    UiController ui;
    loaded(&ui, "APPS\t1\tdemo", "RUNNING\t0");
    press(&ui, nbt::gui::KeyDown, 1);
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "SETTINGS manager live", MANAGER_SETTINGS);
    open_entry(&ui, nbt::gui::EntryStatus);
    /* Maintenance: Status is followed by Self test and Tools (selftest_ui.hpp, tools_ui.hpp). */
    press(&ui, nbt::gui::KeyDown, 1);
    CHECK(ui.focus == ui.managerEntry(nbt::gui::EntrySelfTest));
    press(&ui, nbt::gui::KeyDown, 1);
    CHECK(ui.focus == ui.managerEntry(nbt::gui::EntryTools));
    press(&ui, nbt::gui::KeyUp, 1);
    press(&ui, nbt::gui::KeyUp, 1);
    nbt::gui::StatusFacts &f = ui.facts;
    strcpy(f.keys, "Keys: kept from iDrive");
    strcpy(f.controller, "iDrive controller: read over MOST");
    strcpy(f.pad, "Gamepad: 045e:02d1 could not be opened");
    strcpy(f.padDetail, "  configuration failed; retrying");
    press(&ui, nbt::gui::KeySelect, 1);
    UiView v = view(&ui);
    CHECK(ui.screen == nbt::gui::Status && !strcmp(v.title, "Status") && v.lineCount == 5);
    CHECK(!strcmp(v.lines[0], "Keys: kept from iDrive") &&
          !strcmp(v.lines[3], "  configuration failed; retrying") &&
          !strcmp(v.lines[4], "Last error: none since the manager opened"));
    CHECK(v.itemCount == 1 && !strcmp(v.items[0], "Test the gamepad"));
    CHECK(!strcmp(nbt::gui::screenName(ui.screen), "status"));
    /* No pad: the reason and what to do. */
    press(&ui, nbt::gui::KeySelect, 1);
    v = view(&ui);
    CHECK(ui.screen == nbt::gui::GamepadTest && !strcmp(v.title, "Gamepad test") &&
          v.itemCount == 0 && v.lineCount == 3);
    CHECK(!strcmp(v.lines[2], "Plug a pad into the car's USB port") &&
          !strcmp(v.hint, "BACK on the iDrive controller leaves") && !v.padConnected);
    /* A pad: Sony's names for a DualShock 4, sticks and triggers in percent. */
    strcpy(f.pad, "Gamepad: DualShock 4 (054c:09cc)");
    f.padDetail[0] = 0;
    f.padFamily = nbt::gamepad::DualShock4;
    f.padState.connected = 1;
    f.padState.buttons = NBT_GAMEPAD_SOUTH | NBT_GAMEPAD_LB | NBT_GAMEPAD_VIEW | NBT_GAMEPAD_UP;
    f.padState.lx = -32768;
    f.padState.ly = 16384;
    f.padState.rt = 65535;
    v = view(&ui);
    CHECK(v.lineCount == 5 && !strcmp(v.lines[0], "Gamepad: DualShock 4 (054c:09cc)"));
    CHECK(!strcmp(v.lines[1], "Pressed: Cross L1 Share Up"));
    CHECK(!strcmp(v.lines[2], "Left stick: x -100, y 50") &&
          !strcmp(v.lines[3], "Right stick: x 0, y 0") &&
          !strcmp(v.lines[4], "Triggers: left 0, right 100"));
    CHECK(v.padConnected && v.padLx == -100 && v.padLy == 50 && v.padRt == 100 &&
          v.padButtons == (NBT_GAMEPAD_SOUTH | NBT_GAMEPAD_LB | NBT_GAMEPAD_VIEW | NBT_GAMEPAD_UP));
    /* PUSH and the arrows do nothing here; BACK returns to Status, then to
     * Settings on its own entry. */
    press(&ui, nbt::gui::KeySelect, 1);
    press(&ui, nbt::gui::KeyDown, 0);
    CHECK(ui.screen == nbt::gui::GamepadTest);
    press(&ui, nbt::gui::KeyBack, 1);
    CHECK(ui.screen == nbt::gui::Status);
    press(&ui, nbt::gui::KeyBack, 1);
    CHECK(ui.screen == nbt::gui::Settings && ui.focus == 6);
    /* What the session gathers: here no capture ring, no MOST input and no
     * pad service (host build); the last error screen is kept. */
    nbt::gui::CaptureWatch capture;
    nbt::gui::GamepadInput gamepad;
    ui.fail(0, "Cannot list applications");
    nbt::gui::gatherStatus(ui, capture, gamepad, false);
    CHECK(!strcmp(f.keys, "Keys: unknown") &&
          !strcmp(f.controller, "iDrive controller: not read (no MOST input)"));
    CHECK(!strcmp(f.pad, "Gamepad: not available") && !f.padDetail[0] && !f.padState.connected);
    CHECK(!strcmp(f.lastError, "Cannot list applications") && !ui.captureNote[0]);
    ui.go(nbt::gui::Status);
    nbt::gui::gatherStatus(ui, capture, gamepad, true);
    CHECK(view_contains(&ui, "Last error: Cannot list applications") &&
          view_contains(&ui, "iDrive controller: read over MOST"));
    /* The NBT has no capture shim: no Keys line, nothing to note (docs/original-nbt.md). */
    nbt::platform::selectUnit(nbt::platform::kOriginalNbt);
    nbt::gui::gatherStatus(ui, capture, gamepad, true);
    CHECK(!f.keys[0] && !ui.captureNote[0] && !view_contains(&ui, "Keys:") &&
          !strcmp(view(&ui).lines[0], "iDrive controller: read over MOST"));
    nbt::platform::selectUnit(nbt::platform::kEvo);
    nbt::gui::gatherStatus(ui, capture, gamepad, true);
    CHECK(!strcmp(view(&ui).lines[0], "Keys: unknown"));
    /* The pad lines from the service's report, most telling cause first. */
    nbt::gamepad::Service::Report r;
    memset(&r, 0, sizeof(r));
    char pad[nbt::gui::kTextMax + 1], second[nbt::gui::kTextMax + 1],
        detail[nbt::gui::kTextMax + 1];
    const auto described = [&](const char *line, const char *reason, const char *next = "") {
        nbt::gui::GamepadInput::describe(r, pad, second, detail, sizeof(pad));
        return !strcmp(pad, line) && !strcmp(detail, reason) && !strcmp(second, next);
    };
    CHECK(described("Gamepad: not available", ""));
    r.running = true;
    r.problem.connectError = 19;
    CHECK(described("Gamepad: no USB stack (usbd_connect 19)", ""));
    r.problem.connectError = 0;
    CHECK(described("Gamepad: USB not connected yet", ""));
    r.lockRefused = true;
    CHECK(described("Gamepad: USB held by another process", ""));
    r.lockRefused = false;
    r.owner = true;
    CHECK(described("Gamepad: none found", ""));
    r.problem.vendor = 0x045e;
    r.problem.product = 0x02d1;
    r.problem.step = "configuration failed";
    CHECK(described("Gamepad: 045e:02d1 could not be opened", "  configuration failed; retrying"));
    r.pads[0].family = nbt::gamepad::Gip; // another pad opened meanwhile
    r.pads[0].vendor = 0x045e;
    r.pads[0].product = 0x0b12;
    // The pad that failed keeps its line under the open one.
    CHECK(described("Gamepad: Xbox (045e:0b12)", "  configuration failed; retrying",
                    "Gamepad: 045e:02d1 could not be opened"));
    r.problem.step = NULL;
    CHECK(described("Gamepad: Xbox (045e:0b12)", ""));
    // Two pads, mixed: numbered, as the light bars and the games count them.
    r.pads[1].family = nbt::gamepad::DualShock4;
    r.pads[1].vendor = 0x054c;
    r.pads[1].product = 0x09cc;
    CHECK(described("Gamepad 1: Xbox (045e:0b12)", "", "Gamepad 2: DualShock 4 (054c:09cc)"));
    r.pads[0].family =
        nbt::gamepad::Unsupported; // the first unplugged: the second keeps its number
    CHECK(described("Gamepad 2: DualShock 4 (054c:09cc)", ""));
    nbt::gui::GamepadInput::describePad(r, 1, pad, sizeof(pad));
    CHECK(!strcmp(pad, "Gamepad 2: DualShock 4 (054c:09cc)"));
    nbt::gui::GamepadInput::describePad(r, 0, pad, sizeof(pad));
    CHECK(!pad[0]);
    /* Button names: what fits, in wire order. */
    char text[nbt::gui::kTextMax + 1];
    nbt::gui::buttonNames(nbt::gamepad::Gip, 0, text, sizeof(text));
    CHECK(!strcmp(text, "nothing"));
    nbt::gui::buttonNames(nbt::gamepad::DualSense, NBT_GAMEPAD_VIEW | NBT_GAMEPAD_GUIDE, text,
                          sizeof(text));
    CHECK(!strcmp(text, "Create PS"));
    nbt::gui::buttonNames(nbt::gamepad::Gip, NBT_GAMEPAD_BUTTONS, text, 12);
    CHECK(!strcmp(text, "A B X Y LB")); // what fits
    nbt::gui::buttonNames(nbt::gamepad::Gip, NBT_GAMEPAD_EAST | NBT_GAMEPAD_RIGHT, text,
                          sizeof(text));
    CHECK(!strcmp(text, "B Right"));
}

/* An application this manager does not run (LIST "<app>|update") is tagged in
 * the menu; starting it says it needs an update, and its page still opens, to
 * uninstall it. */
static void test_application_needing_an_update(void) {
    UiController ui;
    loaded(&ui, "APPS\t2\tdemo|update\ttest", "RUNNING\t0");
    UiView v = view(&ui);
    CHECK(ui.needsUpdate[0] && !ui.needsUpdate[1] &&
          !strcmp(v.items[0], "demo  (needs an update)") && !strcmp(v.items[1], "test"));
    ui.queued = nbt::gui::R_RUNNING; /* running from before the update: its status shows */
    exchange(&ui, "RUNNING status", "RUNNING\t1\tdemo|playing");
    CHECK(!strcmp(view(&ui).items[0], "demo  (playing)"));
    ui.queued = nbt::gui::R_RUNNING;
    exchange(&ui, "RUNNING status", "RUNNING\t0");
    press(&ui, nbt::gui::KeySelect, 1);
    CHECK(releaseUi(&ui, nbt::gui::KeySelect) == 1);
    exchange(&ui, "START demo", "ERR incompatible");
    CHECK(!wantsExit(&ui) && view_contains(&ui, "demo needs an update for this manager"));
    exchange(&ui, "RUNNING status", "RUNNING\t0");
    press(&ui, nbt::gui::KeySelect, 1); /* OK closes the dialog */
    options(&ui, "SETTINGS demo live", "SETTINGS\t0\trestart+update");
    CHECK(ui.screen == nbt::gui::Settings && ui.settingsUpdate);
    CHECK(view_contains(&ui, "demo needs an update for this manager") &&
          view_contains(&ui, "Uninstall demo"));
    /* Any other mark, or an empty one, is a protocol error. */
    const char *bad[] = {"APPS\t1\tdemo|old", "APPS\t1\tdemo|", "APPS\t1\t|update",
                         "APPS\t2\tdemo\tdemo|update"};
    for (unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        UiController other;
        CHECK(initUi(&other, "lo", 0) == 0);
        Request request;
        CHECK(other.nextRequest(now, request) == 1 && !strcmp(request.command, "LIST"));
        /* ... the worker's, not the driver's: said, with Retry, and the worker stays. */
        CHECK(other.reply(bad[i], now) == 1 && !other.fatal && other.screen == nbt::gui::Error &&
              view_contains(&other, "Cannot list applications"));
    }
}

static void test_push_starts(void) {
    UiController ui;
    loaded(&ui, "APPS\t2\tdemo\ttest", "RUNNING\t0");
    press(&ui, nbt::gui::KeyDown, 1);
    press(&ui, nbt::gui::KeySelect, 1);
    CHECK(ui.holding);
    idle(&ui); /* nothing until the release */
    CHECK(releaseUi(&ui, nbt::gui::KeySelect) == 1 && !ui.holding);
    CHECK(releaseUi(&ui, nbt::gui::KeySelect) == 0);
    /* Its row says it starts; no line above the list moves it. */
    CHECK(!strcmp(view(&ui).items[1], "test  (starting)") && view(&ui).lineCount == 1);
    /* A start that takes a moment shows its wait in place of the list. */
    CHECK(!strcmp(ui.launching, "test") && !view(&ui).spinner);
    now += nbt::gui::kLaunchShowMs;
    nbt::gui::shortcutStartPoll(ui, now, "/nonexistent");
    CHECK(view(&ui).spinner && view(&ui).depth == 1 && view_contains(&ui, "Starting Test..."));
    press(&ui, nbt::gui::KeyDown, 0);
    exchange(&ui, "START test", "OK");
    CHECK(!ui.launching[0] && !view(&ui).spinner);
    /* Started without the screen (in the background): the manager stays on its
     * list, its row showing it running once read, nothing else. */
    CHECK(!wantsExit(&ui) && ui.screen == nbt::gui::Apps && !view(&ui).modal.shown);
    CHECK(!ui.takeHandover());
    exchange(&ui, "RUNNING status", "RUNNING\t1\ttest");
    CHECK(!wantsExit(&ui) && !ui.takeAppEnded() && !strcmp(view(&ui).items[1], "test  (running)"));

    loaded(&ui, "APPS\t2\tdemo\ttest", "RUNNING\t0");
    press(&ui, nbt::gui::KeySelect, 1);
    /* Let go just before the hold ends: it starts. */
    now += nbt::gui::kHoldMs - 1;
    idle(&ui);
    CHECK(ui.screen == nbt::gui::Apps && view(&ui).progress == -1);
    CHECK(releaseUi(&ui, nbt::gui::KeySelect) == 1);
    exchange(&ui, "START demo", "ERR start");
    /* A failure is a dialog over the list: OK (the push or BACK) closes it and
     * starts nothing; the other keys wait for it. */
    UiView v = view(&ui);
    CHECK(!wantsExit(&ui) && v.modal.shown && !strcmp(v.modal.text, "Cannot start demo") &&
          v.modal.itemCount == 1 && !strcmp(v.modal.items[0], "OK") && v.lineCount == 1);
    exchange(&ui, "RUNNING status", "RUNNING\t0");
    press(&ui, nbt::gui::KeyDown, 0);
    press(&ui, nbt::gui::KeyOption, 0);
    press(&ui, nbt::gui::KeySelect, 1);
    CHECK(!view(&ui).modal.shown && releaseUi(&ui, nbt::gui::KeySelect) == 0 && !ui.queued);
    press(&ui, nbt::gui::KeySelect, 1);
    CHECK(releaseUi(&ui, nbt::gui::KeySelect) == 1);
    exchange(&ui, "START demo", "ERR running");
    CHECK(!wantsExit(&ui) && view_contains(&ui, "demo is already running"));
    exchange(&ui, "RUNNING status", "RUNNING\t1\tdemo");
    CHECK(!wantsExit(&ui) && view_contains(&ui, "demo is already running"));
    press(&ui, nbt::gui::KeyBack, 1); /* BACK closes the dialog, not the manager */
    CHECK(!wantsExit(&ui) && !view(&ui).modal.shown);
    /* Moving away cancels a hold; other keys and releases do nothing. */
    press(&ui, nbt::gui::KeySelect, 1);
    press(&ui, nbt::gui::KeyDown, 1);
    CHECK(!ui.holding && releaseUi(&ui, nbt::gui::KeySelect) == 0);
    CHECK(releaseUi(&ui, nbt::gui::KeyBack) == 0 && releaseUi(NULL, nbt::gui::KeySelect) == 0);
    idle(&ui);
}

/* Background services (docs/service-bridge.md): an application whose service
 * runs alone says so on its row; holding the push stops it. */
static void test_service_rows(void) {
    UiController ui;
    services = "SERVICES\t1\ttest";
    loaded(&ui, "APPS\t2\tdemo\ttest", "RUNNING\t0");
    now += nbt::gui::kPollMs; /* the next poll asks which run only their service */
    exchange(&ui, "RUNNING status", "RUNNING\t0");
    CHECK(!strcmp(view(&ui).items[0], "demo") &&
          !strcmp(view(&ui).items[1], "test  (service running)"));
    /* One the last LIST lacks (installed since) is left out, the others kept. */
    CHECK(nbt::gui::ReplyParser::parseServices(ui, "SERVICES\t2\tother\ttest") == 0);
    CHECK(nbt::gui::ReplyParser::parseServices(ui, "SERVICES\t1\ttest|x") == -1);
    CHECK(nbt::gui::ReplyParser::parseServices(ui, "SERVICES\t2\ttest\ttest") == -1);
    CHECK(ui.service[1] && !ui.service[0]);
    press(&ui, nbt::gui::KeyDown, 1);
    idle(&ui);
    const uint64_t pressed = now;
    press(&ui, nbt::gui::KeySelect, 1);
    now = pressed + nbt::gui::kHoldMs;
    exchange(&ui, "STOP test", "OK");
    CHECK(!strcmp(view(&ui).items[1], "test  (stopping)"));
    CHECK(releaseUi(&ui, nbt::gui::KeySelect) == 0 && !ui.queued);
    services = "SERVICES\t0";
}

/* More installed than the list holds: said once, with the way out; not after each one
 * uninstalled, and never asked while everything fits. */
static void test_hidden_applications(void) {
    char list[4096];
    size_t used = static_cast<size_t>(snprintf(list, sizeof(list), "APPS\t%u", 64u));
    for (unsigned i = 0; i < 64; ++i) {
        used += static_cast<size_t>(snprintf(list + used, sizeof(list) - used, "\tapp-%02u", i));
    }
    UiController ui;
    hidden = "HIDDEN\t6";
    hiddenAsked = 0;
    loaded(&ui, list, "RUNNING\t0");
    now += nbt::gui::kPollMs;
    exchange(&ui, "RUNNING status", "RUNNING\t0");
    CHECK(hiddenAsked == 1 && view(&ui).modal.shown);
    CHECK(!strcmp(view(&ui).modal.text,
                  "Hidden apps: 6. The list shows 64 at most: uninstall one to see the next."));
    press(&ui, nbt::gui::KeySelect, 1);
    releaseUi(&ui, nbt::gui::KeySelect);
    CHECK(!view(&ui).modal.shown && !ui.queued);
    now += nbt::gui::kPollMs;
    exchange(&ui, "RUNNING status", "RUNNING\t0");
    CHECK(hiddenAsked == 1); // one LIST, one question
    hidden = "HIDDEN\t5";
    for (int i = 0; i < 2; ++i) { // fewer, then more
        ui.queued = nbt::gui::R_LIST;
        exchange(&ui, "LIST", list);
        exchange(&ui, "RUNNING status", "RUNNING\t0");
        CHECK(hiddenAsked == 2 + i && view(&ui).modal.shown == i);
        hidden = "HIDDEN\t7";
    }
    unsigned count = 0;
    CHECK(nbt::gui::ReplyParser::parseHidden("HIDDEN\t", count) == -1);
    CHECK(nbt::gui::ReplyParser::parseHidden("HIDDEN\t1\t2", count) == -1);
    CHECK(nbt::gui::ReplyParser::parseHidden("HIDDEN\t123456", count) == -1);

    // A worker that does not answer it, and a list that fits: no notice.
    UiController old;
    hidden = "ERR invalid-command";
    loaded(&old, list, "RUNNING\t0");
    now += nbt::gui::kPollMs;
    exchange(&old, "RUNNING status", "RUNNING\t0");
    CHECK(!view(&old).modal.shown);
    UiController few;
    hiddenAsked = 0;
    loaded(&few, "APPS\t2\tdemo\ttest", "RUNNING\t0");
    now += nbt::gui::kPollMs;
    exchange(&few, "RUNNING status", "RUNNING\t0");
    CHECK(!hiddenAsked && !view(&few).modal.shown);
}

static void test_hold_stops_and_option_opens_settings(void) {
    UiController ui;
    UiView v;
    uint64_t pressed;
    loaded(&ui, "APPS\t2\tdemo\ttest", "RUNNING\t1\ttest");
    /* Holding the push on an application that does not run shows nothing, and
     * letting go then starts nothing. */
    idle(&ui);
    pressed = now;
    press(&ui, nbt::gui::KeySelect, 1);
    now = pressed + nbt::gui::kHoldMs / 2;
    idle(&ui);
    CHECK(!view(&ui).modal.shown);
    now = pressed + nbt::gui::kHoldMs;
    exchange(&ui, "RUNNING status", "RUNNING\t1\ttest"); /* the usual poll, nothing else */
    CHECK(!ui.holding && !ui.queued && ui.screen == nbt::gui::Apps);
    CHECK(releaseUi(&ui, nbt::gui::KeySelect) == 0 && !ui.queued);
    /* On a running one, after half a second a dialog over the menu fills a bar
     * until it is stopped. */
    press(&ui, nbt::gui::KeyDown, 1);
    idle(&ui);
    pressed = now;
    press(&ui, nbt::gui::KeySelect, 1);
    now = pressed + nbt::gui::kHoldShowMs - 1;
    idle(&ui);
    CHECK(!view(&ui).modal.shown && view(&ui).progress == -1);
    now = pressed + nbt::gui::kHoldMs / 2;
    idle(&ui);
    v = view(&ui);
    CHECK(v.modal.shown && v.modal.progress == 50 && !strcmp(v.modal.title, "Stop test"));
    CHECK(!strcmp(v.modal.text, "Keep holding to stop it") && !v.modal.itemCount &&
          v.progress == -1);
    CHECK(!strcmp(v.title, "NBT App Manager dev") && v.focus == 1 && v.itemCount == 3);
    now = pressed + nbt::gui::kHoldMs;
    exchange(&ui, "STOP test", "OK");
    /* Its row says it stops; no line moves the list, no dialog. */
    v = view(&ui);
    CHECK(ui.screen == nbt::gui::Apps && !strcmp(v.items[1], "test  (stopping)") &&
          v.lineCount == 1 && !v.modal.shown);
    CHECK(releaseUi(&ui, nbt::gui::KeySelect) == 0 && !ui.queued); /* starts nothing */
    poll_status(&ui, "STATUS\t0\ttest\tv1\t-\t0\t-\tApplication stopped");
    CHECK(ui.screen == nbt::gui::Apps && !view_contains(&ui, "test stopped") &&
          !view(&ui).modal.shown);
    exchange(&ui, "RUNNING status", "RUNNING\t1\ttest"); /* the fixture runs it again */
    CHECK(!strcmp(view(&ui).items[1], "test  (running)"));
    /* OPTION opens the focused application's settings. */
    press(&ui, nbt::gui::KeyOption, 1);
    exchange(&ui, "SETTINGS test live", TEST_SETTINGS);
    v = view(&ui);
    /* A running application's settings: its own, Start with the car, then
     * stopping and uninstalling it (App shortcuts: Settings > App shortcuts). */
    CHECK(ui.screen == nbt::gui::Settings && !v.modal.shown && !strcmp(v.title, "test settings") &&
          v.itemCount == 4);
    CHECK(!strcmp(v.items[0], "Background color") && !strcmp(v.itemValue[0], "blue") &&
          !strcmp(v.items[1], "Start with the car") && !strcmp(v.itemValue[1], "off") &&
          !strcmp(v.items[2], "Stop test") && !strcmp(v.items[3], "Uninstall test"));
    CHECK(v.itemStyle[0] == nbt::gui::ItemEntry && v.itemStyle[1] == nbt::gui::ItemEntry &&
          v.itemStyle[2] == nbt::gui::ItemAction && v.itemStyle[3] == nbt::gui::ItemAction &&
          v.focus == 0);
    CHECK(view_contains(&ui, "Changes apply when test next starts"));
    /* OPTION does nothing on the settings page. */
    press(&ui, nbt::gui::KeyOption, 0);
    /* BACK returns to the main menu, on the application. */
    press(&ui, nbt::gui::KeyBack, 1);
    CHECK(ui.screen == nbt::gui::Apps && ui.focus == 1);
    exchange(&ui, "RUNNING status", "RUNNING\t1\ttest");
    /* Stopping is an entry like the settings. */
    options(&ui, "SETTINGS test live", TEST_SETTINGS);
    press(&ui, nbt::gui::KeyDown, 1);
    press(&ui, nbt::gui::KeyDown, 1);
    press(&ui, nbt::gui::KeyDown, 1);
    press(&ui, nbt::gui::KeyDown, 0);
    press(&ui, nbt::gui::KeyUp, 1);
    press(&ui, nbt::gui::KeySelect, 1);
    CHECK(ui.screen == nbt::gui::Settings && view_contains(&ui, "Stopping test"));
    exchange(&ui, "STOP test", "OK");
    CHECK(view(&ui).busy);
    press(&ui, nbt::gui::KeySelect, 0); /* busy until the stop has finished */
    press(&ui, nbt::gui::KeyBack, 0);
    exchange(&ui, "STATUS", "STATUS\t0\ttest\tv1\t-\t0\t-\tStopping application");
    poll_status(&ui, "STATUS\t0\ttest\tv1\t-\t0\t-\tApplication stopped");
    CHECK(ui.screen == nbt::gui::Settings && !strcmp(view(&ui).toast, "test stopped"));
    exchange(&ui, "RUNNING status", "RUNNING\t0");
    v = view(&ui);
    /* Focus stays on the third item, now Uninstall (which asks first). */
    CHECK(v.itemCount == 3 && !strcmp(v.items[0], "Background color") && v.focus == 2 &&
          !strcmp(v.items[2], "Uninstall test") && !v.busy);
    idle(&ui);
    press(&ui, nbt::gui::KeyBack, 1);
    CHECK(ui.screen == nbt::gui::Apps && ui.focus == 1 && !view_contains(&ui, "test stopped"));
    exchange(&ui, "RUNNING status", "RUNNING\t0");
    CHECK(!strcmp(view(&ui).items[1], "test"));
    /* Nothing to set and not running: Start with the car and Uninstall; BACK leaves. */
    press(&ui, nbt::gui::KeyUp, 1);
    options(&ui, "SETTINGS demo live", "SETTINGS\t0\trestart+version:1.2.3-beta");
    v = view(&ui);
    CHECK(!strcmp(v.title, "demo settings") && view_contains(&ui, "demo has no settings") &&
          view_contains(&ui, "Version 1.2.3-beta"));
    CHECK(v.itemCount == 2 && !strcmp(v.items[0], "Start with the car") &&
          !strcmp(v.items[1], "Uninstall demo") && v.itemStyle[1] == nbt::gui::ItemAction);
    press(&ui, nbt::gui::KeyBack, 1);
    CHECK(ui.screen == nbt::gui::Apps && ui.focus == 0);
}

static void test_application_on_the_panel_ends(void) {
    UiController ui;
    loaded(&ui, "APPS\t1\ttest", "RUNNING\t0");
    press(&ui, nbt::gui::KeySelect, 1);
    CHECK(releaseUi(&ui, nbt::gui::KeySelect) == 1);
    exchange(&ui, "START test", "OK screen");
    CHECK(ui.takeHandover() && !ui.takeHandover() && !ui.takeAppEnded());
    /* Not running yet is not an end; running, then gone, is (BACK in it). */
    now += nbt::gui::kPollMs;
    exchange(&ui, "RUNNING status", "RUNNING\t0");
    CHECK(!ui.takeAppEnded());
    now += nbt::gui::kPollMs;
    exchange(&ui, "RUNNING status", "RUNNING\t1\ttest");
    CHECK(!ui.takeAppEnded());
    now += nbt::gui::kPollMs;
    exchange(&ui, "RUNNING status", "RUNNING\t0");
    CHECK(ui.takeAppEnded() && !ui.takeAppEnded());
    /* Without a hand-over, an application ending means nothing here. */
    now += nbt::gui::kPollMs;
    exchange(&ui, "RUNNING status", "RUNNING\t1\ttest");
    now += nbt::gui::kPollMs;
    exchange(&ui, "RUNNING status", "RUNNING\t0");
    CHECK(!ui.takeAppEnded());
}

/* Install pressed while the second's STATUS poll was under way: the press was
 * dropped (inputBusy), so a car owner's first push only redrew the question.
 * It is pressed again once the poll is answered, unless the question changed. */
static void test_press_during_poll(void) {
    const char *verified =
        "STATUS\t2\tfresh\t-\tv1\t1\t" DIGEST_A "\tPackage verified; approve in iDrive";
    UiController ui;
    loaded(&ui, "APPS\t1\tother", "RUNNING\t0");
    open_session(&ui, "SESSION lo 0", "SESSION\t127.0.0.1:4567");
    exchange(&ui, "STATUS", "STATUS\t1\t-\t-\t-\t0\t-\tReady for upload");
    poll_status(&ui, verified);
    CHECK(ui.screen == nbt::gui::Review);
    press(&ui, nbt::gui::KeyUp, 1);
    now += nbt::gui::kPollMs;
    Request poll;
    CHECK(ui.nextRequest(now, poll) == 1 && !strcmp(poll.command, "STATUS"));
    press(&ui, nbt::gui::KeySelect, 0); // the poll is under way
    CHECK(ui.screen == nbt::gui::Review && ui.queued == nbt::gui::R_NONE);
    exchange_reply(&ui, verified);
    exchange(&ui, "APPROVE " DIGEST_A " normal", "OK installing");
    CHECK(ui.screen == nbt::gui::Progress);

    // The question changed while the poll was answered: the press is not carried over.
    UiController other;
    loaded(&other, "APPS\t1\tother", "RUNNING\t0");
    open_session(&other, "SESSION lo 0", "SESSION\t127.0.0.1:4567");
    exchange(&other, "STATUS", "STATUS\t1\t-\t-\t-\t0\t-\tReady for upload");
    poll_status(&other, verified);
    press(&other, nbt::gui::KeyUp, 1);
    now += nbt::gui::kPollMs;
    CHECK(other.nextRequest(now, poll) == 1 && !strcmp(poll.command, "STATUS"));
    press(&other, nbt::gui::KeySelect, 0);
    exchange_reply(&other,
                   "STATUS\t2\tfresh\t-\tv2\t2\t" DIGEST_B "\tPackage verified; approve in iDrive");
    CHECK(other.screen == nbt::gui::Review && !strcmp(other.review.proposed, "v2"));
    idle(&other);
    CHECK(other.screen == nbt::gui::Review && other.queued == nbt::gui::R_NONE);
}

/* crash-intake #36: Open on an install's result started the new application
 * before the list had it. The next RUNNING named it, the GUI took that for a
 * protocol error, stopped its worker channel and ended (status 1, stage
 * closing.done (run.worker)). Open now reads the list first, as OK does, and a
 * RUNNING naming an application the last LIST lacks reads it again. */
static void test_open_after_install(void) {
    UiController ui;
    loaded(&ui, "APPS\t1\tother", "RUNNING\t0");
    open_session(&ui, "SESSION lo 0", "SESSION\t127.0.0.1:4567");
    exchange(&ui, "STATUS", "STATUS\t1\t-\t-\t-\t0\t-\tReady for upload");
    poll_status(&ui,
                "STATUS\t2\tfresh\t-\tv1\t1\t" DIGEST_A "\tPackage verified; approve in iDrive");
    press(&ui, nbt::gui::KeyUp, 1);
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "APPROVE " DIGEST_A " normal", "OK installing");
    poll_status(&ui, "STATUS\t4\tfresh\tv1\t-\t0\t-\tApplication installed");
    CHECK(ui.screen == nbt::gui::Result && ui.resultCanLaunch());
    press(&ui, nbt::gui::KeyUp, 1);
    press(&ui, nbt::gui::KeySelect, 1); // Open
    CHECK(ui.screen == nbt::gui::Apps && !strcmp(ui.launching, "fresh"));
    exchange(&ui, "LIST", "APPS\t2\tother\tfresh");
    CHECK(ui.queued == nbt::gui::R_START && !strcmp(ui.launching, "fresh") &&
          !strcmp(ui.apps[ui.appMenu.appAt(ui.focus, ui.appCount)], "fresh"));
    exchange(&ui, "START fresh", "OK screen");
    CHECK(ui.takeHandover());
    now += nbt::gui::kPollMs;
    exchange(&ui, "RUNNING status", "RUNNING\t1\tfresh");
    CHECK(!ui.fatal && ui.screen == nbt::gui::Apps && ui.running[1] && !ui.listStale);

    /* The car's sequence before the fix: started from the result, the list
     * without it. RUNNING naming it is no error: the list is read again, at
     * most once in kStaleListMs while it stays unlisted. */
    UiController car;
    loaded(&car, "APPS\t1\tother", "RUNNING\t0");
    car.queued = nbt::gui::R_START;
    strcpy(car.target, "fresh");
    exchange(&car, "START fresh", "OK screen");
    CHECK(car.takeHandover());
    now += nbt::gui::kPollMs;
    exchange(&car, "RUNNING status", "RUNNING\t1\tfresh");
    CHECK(!car.fatal && car.screen == nbt::gui::Apps && car.listStale && car.targetRunning &&
          car.queued == nbt::gui::R_LIST);
    exchange(&car, "LIST", "APPS\t1\tother"); // still without it
    exchange(&car, "RUNNING status", "RUNNING\t2\tfresh\tother");
    CHECK(!car.fatal && car.listStale && car.running[0] && car.queued != nbt::gui::R_LIST);
    now += nbt::gui::kStaleListMs;
    exchange(&car, "RUNNING status", "RUNNING\t1\tfresh");
    CHECK(!car.fatal && car.queued == nbt::gui::R_LIST);
    exchange(&car, "LIST", "APPS\t2\tother\tfresh");
    exchange(&car, "RUNNING status", "RUNNING\t1\tfresh");
    CHECK(!car.fatal && !car.listStale && car.running[1] && car.queued != nbt::gui::R_LIST);
    /* Malformed is still an error, with Retry: a listed application twice, a bad name. */
    now += nbt::gui::kPollMs;
    Request request;
    CHECK(car.nextRequest(now, request) == 1 && !strcmp(request.command, "RUNNING status"));
    CHECK(car.reply("RUNNING\t3\tfresh\tnew\tfresh", now) == 1 && !car.fatal &&
          car.screen == nbt::gui::Error);
}

/* An App shortcut's application starting (shortcut_ui.hpp): "Starting
 * <app>..." and a turning spinner from the first frame, no list, no keys but
 * BACK, until it has the panel or its start failed. */
static void shortcut_record(const char *path, const char *word, const char *app) {
    nbt::gui::ShortcutRecord record;
    memset(&record, 0, sizeof(record));
    record.ms = now;
    record.word = !strcmp(word, "start") ? nbt::gui::ShortcutStart : nbt::gui::ShortcutOpen;
    snprintf(record.app, sizeof(record.app), "%s", app);
    CHECK(nbt::gui::shortcutRecordWrite(path, record));
}

static bool launching(const UiController &ui, const char *app) {
    const UiView v = view(&ui);
    return !strcmp(ui.launching, app) && v.spinner && !v.itemCount && v.lineCount == 1 &&
           strstr(v.lines[0], "Starting ") && strstr(v.lines[0], "...") && !v.modal.shown;
}

static void test_shortcut_launch_screen(void) {
    char dir[] = "/tmp/nbt-ui-shortcut-XXXXXX";
    CHECK(mkdtemp(dir));
    char path[64];
    snprintf(path, sizeof(path), "%s/record", dir);
    nbt::gui::ShortcutRecord read;
    {
        UiController ui;
        CHECK(initUi(&ui, "lo", 0) == 0);
        now += 1000;
        shortcut_record(path, "start", "test");
        nbt::gui::shortcutStartPoll(ui, now, path);
        CHECK(ui.screen == nbt::gui::Loading && launching(ui, "test"));
        CHECK(view(&ui).spinAngle == 0 && !view(&ui).busy);
        now += 120;
        nbt::gui::shortcutStartPoll(ui, now, path);
        CHECK(view(&ui).spinAngle == 36); // a step each 50 ms
        CHECK(nbt::gui::shortcutRecordRead(path, read) && read.word == nbt::gui::ShortcutStart);
        exchange(&ui, "LIST", "APPS\t2\tdoom\ttest");
        exchange(&ui, "RUNNING status", "RUNNING\t0");
        CHECK(ui.screen == nbt::gui::Apps && launching(ui, "test"));
        CHECK(pressUi(&ui, nbt::gui::KeyDown) == 0 && pressUi(&ui, nbt::gui::KeySelect) == 0);
        CHECK(ui.focus == 0 && !ui.holding);
        nbt::gui::shortcutStartPoll(ui, now, path); // at once once the list is there
        CHECK(nbt::gui::shortcutRecordRead(path, read) && read.word == nbt::gui::ShortcutTaken);
        exchange(&ui, "START test", "OK screen");
        CHECK(launching(ui, "test") && view(&ui).depth == 1);
        // Handed the panel: its wait goes on until its picture shows (the session).
        CHECK(ui.takeHandover() && launching(ui, "test"));
        now += 400;
        nbt::gui::shortcutStartPoll(ui, now, path);
        CHECK(launching(ui, "test"));
        ui.launching[0] = 0;
        UiView v = view(&ui);
        CHECK(!v.spinner && v.itemCount == 3 && !v.depth); // the list, when the manager shows again
    }
    {
        /* A start that fails: the list says why. */
        UiController ui;
        CHECK(initUi(&ui, "lo", 0) == 0);
        now += 1000;
        shortcut_record(path, "start", "test");
        nbt::gui::shortcutStartPoll(ui, now, path);
        exchange(&ui, "LIST", "APPS\t1\ttest");
        exchange(&ui, "RUNNING status", "RUNNING\t0");
        nbt::gui::shortcutStartPoll(ui, now, path);
        exchange(&ui, "START test", "ERR screen");
        CHECK(!ui.launching[0] && !view(&ui).spinner && view(&ui).modal.shown);
    }
    {
        /* Started in the background: its row says it runs. */
        UiController ui;
        CHECK(initUi(&ui, "lo", 0) == 0);
        now += 1000;
        shortcut_record(path, "start", "test");
        nbt::gui::shortcutStartPoll(ui, now, path);
        exchange(&ui, "LIST", "APPS\t1\ttest");
        exchange(&ui, "RUNNING status", "RUNNING\t0");
        nbt::gui::shortcutStartPoll(ui, now, path);
        exchange(&ui, "START test", "OK");
        CHECK(!ui.launching[0] && !view(&ui).spinner);
    }
    {
        /* Not installed any more, an old record, a plain open: the list. */
        UiController ui;
        CHECK(initUi(&ui, "lo", 0) == 0);
        now += 1000;
        shortcut_record(path, "start", "gone");
        nbt::gui::shortcutStartPoll(ui, now, path);
        CHECK(launching(ui, "gone"));
        exchange(&ui, "LIST", "APPS\t1\ttest");
        exchange(&ui, "RUNNING status", "RUNNING\t0");
        nbt::gui::shortcutStartPoll(ui, now, path);
        CHECK(!ui.launching[0] && !ui.queued && view(&ui).itemCount == 2);
        UiController stale;
        CHECK(initUi(&stale, "lo", 0) == 0);
        now += 1000;
        shortcut_record(path, "start", "test");
        now += nbt::gui::kShortcutFreshMs + 1;
        nbt::gui::shortcutStartPoll(stale, now, path);
        CHECK(!stale.launching[0]);
        UiController open;
        CHECK(initUi(&open, "lo", 0) == 0);
        now += 1000;
        shortcut_record(path, "open", "");
        nbt::gui::shortcutStartPoll(open, now, path);
        CHECK(!open.launching[0] && view(&open).screen == nbt::gui::Loading &&
              !view(&open).waitIcon);
        /* A list that never comes: not stuck on it past the record's life. */
        UiController slow;
        CHECK(initUi(&slow, "lo", 0) == 0);
        now += 1000;
        shortcut_record(path, "start", "test");
        nbt::gui::shortcutStartPoll(slow, now, path);
        CHECK(launching(slow, "test"));
        now += nbt::gui::kShortcutFreshMs;
        nbt::gui::shortcutStartPoll(slow, now, path);
        CHECK(launching(slow, "test"));
        now += 1;
        nbt::gui::shortcutStartPoll(slow, now, path);
        CHECK(!slow.launching[0] && view(&slow).screen == nbt::gui::Loading &&
              !view(&slow).waitIcon);
    }
    {
        /* Drawn: the centred line and the spinner, its turn redrawn alone. */
        enum { W = 640, H = 240 };
        static unsigned char memory[W * H * 4];
        Frame frame;
        frame.pixels = memory;
        frame.bytes = sizeof(memory);
        frame.width = W;
        frame.height = H;
        frame.stride = W * 4;
        UiController ui;
        CHECK(initUi(&ui, "lo", 0) == 0);
        now += 1000;
        shortcut_record(path, "start", "test");
        nbt::gui::shortcutStartPoll(ui, now, path);
        UiView v = view(&ui);
        CHECK(renderUi(&v, NULL, &frame) == 0);
        UiRenderer renderer;
        nbt::gui::Area changed;
        UiRenderer::prepare(v, now);
        CHECK(renderer.render(v, NULL, frame, &changed).ok());
        UiRenderer::prepare(v, now + 200); // the wait mark has moved on
        CHECK(renderer.render(v, NULL, frame, &changed).ok());
        const size_t mark = 2u * nbt::ui::art::kLoading.size; // the wait mark alone
        CHECK(!changed.empty() && changed.width <= mark && changed.height <= mark);
    }
    unlink(path);
    rmdir(dir);
}

static void test_new_application(void) {
    UiController ui;
    char approve[160];
    loaded(&ui, "APPS\t0", "RUNNING\t0");
    open_session(&ui, "SESSION lo 0", "SESSION\t127.0.0.1:4567");
    /* Nothing of it installed: a new application, signed with the apps key. */
    poll_status(&ui,
                "STATUS\t2\ttest\t-\tv2\t2\t" DIGEST_A "\tPackage verified; approve in iDrive");
    CHECK(!strcmp(view(&ui).title, "Review new application") && view_contains(&ui, "Version v2") &&
          view(&ui).itemCount == 2); /* Reject, Install */
    press(&ui, nbt::gui::KeyUp, 1);
    press(&ui, nbt::gui::KeySelect, 1); /* Install: the one confirmation */
    snprintf(approve, sizeof(approve), "APPROVE %s normal", DIGEST_A);
    exchange(&ui, approve, "OK installing");
    poll_status(&ui, "STATUS\t4\ttest\tv2\t-\t0\t-\tApplication installed");
    CHECK(ui.screen == nbt::gui::Result && view_contains(&ui, "v2"));
    /* It closes by itself after a while, its bar draining meanwhile: back on
     * the main menu, the list is read again and has it. */
    CHECK(view(&ui).countdown == 100 && view(&ui).depth == 1);
    now += 3000; /* looked at for a next package only: nothing of it changes */
    exchange(&ui, "STATUS", "STATUS\t0\t-\t-\t-\t0\t-\tIdle");
    CHECK(ui.screen == nbt::gui::Result && view(&ui).countdown == 62);
    now += nbt::gui::kResultCloseMs - 3000;
    exchange(&ui, "LIST", "APPS\t1\ttest");
    exchange(&ui, "RUNNING status", "RUNNING\t0");
    CHECK(!strcmp(view(&ui).items[0], "test"));
    /* A reason too long for one line is wrapped at a space, not cut. */
    open_session(&ui, "SESSION lo 0", "SESSION\t127.0.0.1:4567");
    poll_status(&ui, "STATUS\t5\t-\t-\t-\t0\t-\tPackage rejected: package not signed by an "
                     "authorized key for this application");
    UiView v = view(&ui);
    CHECK(ui.screen == nbt::gui::Result && v.lineCount == 3);
    CHECK(!strcmp(v.lines[1], "Package rejected: package not signed by an") &&
          !strcmp(v.lines[2], "authorized key for this application"));
}

static void test_uninstall(void) {
    UiController ui;
    UiView v;
    loaded(&ui, "APPS\t2\tdemo\ttest", "RUNNING\t0");
    options(&ui, "SETTINGS demo live", "SETTINGS\t0\trestart");
    /* Uninstall (after Start with the car) asks first, with No focused. */
    press(&ui, nbt::gui::KeyDown, 1);
    press(&ui, nbt::gui::KeySelect, 1);
    v = view(&ui);
    CHECK(ui.screen == nbt::gui::Uninstall && !strcmp(v.title, "Uninstall demo?") && v.focus == 0);
    CHECK(v.itemCount == 2 && !strcmp(v.items[0], "No") && !strcmp(v.items[1], "Yes, uninstall"));
    CHECK(view_contains(&ui, "demo and all its data are deleted") && !ui.queued);
    press(&ui, nbt::gui::KeySelect, 1);
    CHECK(ui.screen == nbt::gui::Settings && ui.focus == ui.uninstallItem() && !ui.queued);
    press(&ui, nbt::gui::KeySelect, 1);
    press(&ui, nbt::gui::KeyBack, 1);
    CHECK(ui.screen == nbt::gui::Settings && !ui.queued);
    /* The worker's refusals come back to the settings with the reason. */
    const char *const refusals[][2] = {{"ERR running", "Stop demo first"},
                                       {"ERR busy", "Busy; uninstall demo later"},
                                       {"ERR remove", "Cannot uninstall demo"}};
    for (size_t i = 0; i < sizeof(refusals) / sizeof(refusals[0]); ++i) {
        press(&ui, nbt::gui::KeySelect, 1);
        press(&ui, nbt::gui::KeyDown, 1);
        press(&ui, nbt::gui::KeySelect, 1);
        CHECK(view_contains(&ui, "Uninstalling demo") && view(&ui).busy);
        press(&ui, nbt::gui::KeySelect, 0);
        exchange(&ui, "REMOVE demo", refusals[i][0]);
        CHECK(ui.screen == nbt::gui::Settings && view_contains(&ui, refusals[i][1]));
        exchange(&ui, "RUNNING status", "RUNNING\t0");
    }
    /* Done: the main menu without it. */
    press(&ui, nbt::gui::KeySelect, 1);
    press(&ui, nbt::gui::KeyDown, 1);
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "REMOVE demo", "OK");
    CHECK(ui.screen == nbt::gui::Apps && ui.focus == 0 &&
          !strcmp(view(&ui).toast, "demo uninstalled"));
    exchange(&ui, "LIST", "APPS\t1\ttest");
    exchange(&ui, "RUNNING status", "RUNNING\t0");
    v = view(&ui);
    CHECK(ui.appCount == 1 && !strcmp(v.items[0], "test") && !strcmp(v.toast, "demo uninstalled") &&
          !v.modal.shown);
    /* The manager's own settings offer no Uninstall. */
    press(&ui, nbt::gui::KeyDown, 1);
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "SETTINGS manager live", MANAGER_SETTINGS);
    CHECK(view(&ui).itemCount == 6 && !view_contains(&ui, "Uninstall"));
}

static void test_stop_failures(void) {
    UiController ui;
    loaded(&ui, "APPS\t1\ttest", "RUNNING\t1\ttest");
    options(&ui, "SETTINGS test live", "SETTINGS\t0\trestart");
    CHECK(view(&ui).itemCount == 3 && !strcmp(view(&ui).items[1], "Stop test"));
    CHECK(view_contains(&ui, "test has no settings"));
    press(&ui, nbt::gui::KeyDown, 1);
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "STOP test", "ERR stop");
    CHECK(ui.screen == nbt::gui::Settings && view_contains(&ui, "Cannot stop test"));
    exchange(&ui, "RUNNING status", "RUNNING\t1\ttest");
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "STOP test", "OK");
    exchange(&ui, "STATUS", "STATUS\t5\ttest\tv1\t-\t0\t-\tcannot stop application");
    CHECK(view_contains(&ui, "Cannot stop test"));
    exchange(&ui, "RUNNING status", "RUNNING\t1\ttest");
    /* Unreadable settings leave the main menu with a message. */
    press(&ui, nbt::gui::KeyBack, 1);
    exchange(&ui, "RUNNING status", "RUNNING\t1\ttest");
    options(&ui, "SETTINGS test live", "ERR settings");
    CHECK(ui.screen == nbt::gui::Apps && ui.focus == 0 &&
          view_contains(&ui, "Cannot read test settings") && view(&ui).modal.shown);
    exchange(&ui, "RUNNING status", "RUNNING\t1\ttest");
    idle(&ui);
    press(&ui, nbt::gui::KeyDown, 0); /* the dialog first */
    press(&ui, nbt::gui::KeyBack, 1);
    press(&ui, nbt::gui::KeyDown, 1);
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "SETTINGS manager live", "ERR settings");
    CHECK(ui.screen == nbt::gui::Apps && ui.focus == 1 &&
          view_contains(&ui, "Cannot read settings"));
}

static void test_install_flow(void) {
    UiController ui;
    char link[160], approve[160];
    loaded(&ui, "APPS\t1\ttest", "RUNNING\t0");
    open_session(&ui, "SESSION lo 0", "SESSION\t127.0.0.1:4567");
    CHECK(!strcmp(view(&ui).title, "Install or update"));
    CHECK(ui.updating()); /* from the session on, the GUI does not close for idling */
    CHECK(view_contains(&ui, "Waiting for a paired phone"));
    CHECK(pairingLink(&ui, link, sizeof(link)) == -1);
    poll_status(&ui,
                "STATUS\t2\ttest\tv1\tv2\t2\t" DIGEST_A "\tPackage verified; approve in iDrive");
    CHECK(pairingLink(&ui, link, sizeof(link)) == -1);
    CHECK(!strcmp(view(&ui).title, "Review update"));
    /* What the driver can act on, and nothing internal (no hash, no sequence). */
    CHECK(view_contains(&ui, "v1 \xE2\x80\x93 v2") && !view_contains(&ui, "01234567") &&
          !view_contains(&ui, "sequence") && view(&ui).itemCount == 2);
    /* An update lists only the permissions it adds; driving says how far control goes. */
    CHECK(!view_contains(&ui, "Uses:") && !view_contains(&ui, "can:"));
    poll_status(&ui, "STATUS\t2\ttest\tv1\tv2\t2\t" DIGEST_A
                     "\tPackage verified; approve in iDrive\t-\tperm:e0e:a02");
    CHECK(lines_contain(&ui, "Now also uses: car data, phone screen") &&
          lines_contain(&ui, "Now also can: control the car (even while driving)") &&
          !lines_contain(&ui, "engine data"));
    /* Install is the one confirmation: no second screen. */
    press(&ui, nbt::gui::KeyUp, 1);
    press(&ui, nbt::gui::KeySelect, 1);
    CHECK(ui.screen == nbt::gui::Progress && view(&ui).installCard && view_contains(&ui, "test") &&
          view_contains(&ui, "v2") && ui.updating());
    CHECK(installing(&ui) && home(&ui) == 0 && !wantsExit(&ui));
    snprintf(approve, sizeof(approve), "APPROVE %s normal", DIGEST_A);
    exchange(&ui, approve, "OK installing");
    /* Two bars: the whole install (Download done: a quarter), then its step. */
    exchange(&ui, "STATUS", "STATUS\t3\ttest\tv1\tv2\t2\t" DIGEST_A "\tStopping application");
    UiView bars = view(&ui);
    CHECK(view_contains(&ui, "Stopping application") && bars.progress == 33 &&
          bars.stepProgress == 0 && !strcmp(bars.stepLabel, "Unpack (2/3)"));
    progress = "PROGRESS\t2\t60";
    poll_status(&ui, "STATUS\t3\ttest\tv1\tv2\t2\t" DIGEST_A "\tInstalling update");
    bars = view(&ui);
    CHECK(bars.progress == 53 && bars.stepProgress == 60);
    progress = "PROGRESS\t3\t0";
    poll_status(&ui, "STATUS\t3\ttest\tv1\tv2\t2\t" DIGEST_A "\tInstalling update");
    // Put in its place: no step of its own, the end of Unpack.
    CHECK(!strcmp(view(&ui).stepLabel, "Unpack (2/3)") && view(&ui).progress == 66);
    /* The health check: the worker's share of it. */
    progress = "PROGRESS\t4\t50";
    poll_status(&ui, "STATUS\t3\ttest\tv1\tv2\t2\t" DIGEST_A "\tChecking application health");
    bars = view(&ui);
    CHECK(bars.progress == 83 && bars.stepProgress == 50 && !strcmp(bars.stepLabel, "Check (3/3)"));
    progress = "PROGRESS\t4\t100";
    poll_status(&ui, "STATUS\t3\ttest\tv1\tv2\t2\t" DIGEST_A "\tStopping application");
    CHECK(view(&ui).progress == 100);
    progress = "PROGRESS\t0\t0";
    press(&ui, nbt::gui::KeyBack, 0);
    poll_status(&ui, "STATUS\t4\ttest\tv2\t-\t0\t-\tUpdate installed");
    CHECK(ui.screen == nbt::gui::Result && view_contains(&ui, "Update installed") &&
          view_contains(&ui, "v2") && !ui.restart.dueMs);
    /* A turn of the knob keeps it open: read at leisure. */
    (void)pressUi(&ui, nbt::gui::KeyDown);
    now += nbt::gui::kResultCloseMs;
    exchange(&ui, "STATUS", "STATUS\t4\ttest\tv2\t-\t0\t-\tUpdate installed");
    CHECK(ui.screen == nbt::gui::Result && view(&ui).countdown == -1);
    press(&ui, nbt::gui::KeySelect, 1);
    CHECK(ui.screen == nbt::gui::Apps && ui.focus == 1 && !installing(&ui) && !ui.app[0] &&
          !ui.updating());
    exchange(&ui, "LIST", "APPS\t1\ttest"); /* reloaded: an install may add one */
    exchange(&ui, "RUNNING status", "RUNNING\t1\ttest");
    idle(&ui);
    CHECK(home(&ui) == 1 && wantsExit(&ui) && home(NULL) == 0);
}

/* What arrives says what it is: a new application's two steps and an NBT
 * Manager release's, from the start. */
static void test_upload_named(void) {
    UiController ui;
    loaded(&ui, "APPS\t1\ttest", "RUNNING\t0");
    menuStatus = "STATUS\t7\tfresh\t-\tv1\t0\t-\tReceiving the package";
    progress = "PROGRESS\t1\t40";
    now += nbt::gui::kPollMs;
    exchange(&ui, "RUNNING status", "RUNNING\t0");
    menuStatus = "STATUS\t0\t-\t-\t-\t0\t-\tIdle";
    UiView v = view(&ui);
    CHECK(ui.screen == nbt::gui::Progress && !strcmp(v.installName, "fresh") &&
          !strcmp(v.installVersion, "Version v1") && v.installCount == 2 && v.progress == 20);
    poll_status(&ui, "STATUS\t7\tmanager\t-\t-\t0\t-\tReceiving the package");
    v = view(&ui);
    CHECK(!strcmp(v.installName, "NBT Manager") && !v.installVersion[0] && v.installCount == 2 &&
          v.installSteps[1] == NBT_STEP_MOVE);
}

/* "Update all" from a phone: the first package's review says so, the others
 * install without one and follow each result without a push. */
static void test_update_run(void) {
    UiController ui;
    loaded(&ui, "APPS\t2\tother\ttest", "RUNNING\t0");
    menuStatus = "STATUS\t7\t-\t-\t-\t0\t-\tReceiving the package";
    now += nbt::gui::kPollMs;
    exchange(&ui, "RUNNING status", "RUNNING\t0");
    menuStatus = "STATUS\t0\t-\t-\t-\t0\t-\tIdle";
    CHECK(ui.screen == nbt::gui::Progress && ui.receiving);
    poll_status(&ui, "STATUS\t2\ttest\tv1\tv2\t2\t" DIGEST_A
                     "\tPackage verified; approve in iDrive\t-\tperm:0:0\trun:1:2");
    CHECK(ui.screen == nbt::gui::Review &&
          lines_contain(&ui, "Update 1 of 2: Install approves them all"));
    press(&ui, nbt::gui::KeyUp, 1);
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "APPROVE " DIGEST_A " normal", "OK installing");
    poll_status(&ui, "STATUS\t3\ttest\tv1\tv2\t2\t" DIGEST_A
                     "\tInstalling update\t-\tperm:0:0\trun:1:2");
    /* The phone sends the next package as soon as this one ended: its
     * download, never "Update not installed". */
    poll_status(&ui, "STATUS\t7\t-\t-\t-\t0\t-\tReceiving the package");
    CHECK(ui.screen == nbt::gui::Progress && ui.receiving &&
          !view_contains(&ui, "Update not installed"));
    poll_status(&ui, "STATUS\t3\ttest\tv1\tv2\t2\t" DIGEST_A
                     "\tInstalling update\t-\tperm:0:0\trun:1:2");
    poll_status(&ui, "STATUS\t4\ttest\tv2\t-\t0\t-\tUpdate installed");
    CHECK(ui.screen == nbt::gui::Result);
    /* Its result is polled: the run's next package takes the screen. */
    progress = "PROGRESS\t1\t10";
    poll_status(&ui, "STATUS\t7\t-\t-\t-\t0\t-\tReceiving the package");
    CHECK(ui.screen == nbt::gui::Progress && ui.receiving);
    progress = "PROGRESS\t1\t100";
    poll_status(&ui, "STATUS\t1\t-\t-\t-\t0\t-\tChecking the package");
    progress = "PROGRESS\t2\t0";
    poll_status(&ui, "STATUS\t3\tother\tv1\tv2\t2\t" DIGEST_A
                     "\tInstalling update\t-\tperm:0:0\trun:2:2");
    CHECK(ui.screen == nbt::gui::Progress && !ui.receiving && !strcmp(ui.app, "other") &&
          !strcmp(view(&ui).stepLabel, "Unpack (2/3)") && view_contains(&ui, "other"));
    progress = "PROGRESS\t0\t0";
    poll_status(&ui, "STATUS\t4\tother\tv2\t-\t0\t-\tUpdate installed");
    CHECK(ui.screen == nbt::gui::Result && view_contains(&ui, "Update installed"));
    /* The run's last: the result stays, whatever the worker says next. */
    poll_status(&ui, "STATUS\t0\t-\t-\t-\t0\t-\tIdle");
    CHECK(ui.screen == nbt::gui::Result && view_contains(&ui, "Update installed"));
    /* A malformed run field is a protocol error. */
    nbt::gui::WorkerStatus parsed;
    CHECK(nbt::gui::ReplyParser::parseStatus(
              "STATUS\t2\ttest\tv1\tv2\t2\t" DIGEST_A "\tm\t-\tperm:0:0\trun:3:2", parsed) == -1);
    CHECK(nbt::gui::ReplyParser::parseStatus(
              "STATUS\t2\ttest\tv1\tv2\t2\t" DIGEST_A "\tm\t-\tperm:0:0\trun:2:2", parsed) == 0 &&
          parsed.runIndex == 2 && parsed.runTotal == 2);
}

/* "Update all" as one batch: the packages arrive and are checked one after the
 * other, one review lists them all, Install all installs them in order. */
static void test_update_batch(void) {
    UiController ui;
    loaded(&ui, "APPS\t3\tgauges\tother\ttest", "RUNNING\t0");
    /* One screen while the three arrive: which one, one bar for all. */
    menuStatus = "STATUS\t7\t-\t-\t-\t0\t-\tReceiving the package\t-\tperm:0:0\trecv:0:3";
    progress = "PROGRESS\t1\t60";
    now += nbt::gui::kPollMs;
    exchange(&ui, "RUNNING status", "RUNNING\t0");
    menuStatus = "STATUS\t0\t-\t-\t-\t0\t-\tIdle";
    CHECK(ui.screen == nbt::gui::Progress && ui.receiving);
    UiView v = view(&ui);
    CHECK(!strcmp(v.title, "Update all: 3 updates") && view_contains(&ui, "Receiving a package") &&
          view_contains(&ui, "Update 1 of 3") && !strcmp(v.stepLabel, "Receive (1/2)") &&
          v.stepProgress == 20 && v.progress == 10);
    progress = "PROGRESS\t1\t100";
    poll_status(&ui, "STATUS\t1\t-\t-\t-\t0\t-\tChecking the package\t-\tperm:0:0\trecv:1:3");
    v = view(&ui);
    CHECK(ui.screen == nbt::gui::Progress && ui.receiving && view_contains(&ui, "Update 1 of 3") &&
          v.stepProgress == 33 && !view_contains(&ui, "Checking the package"));
    poll_status(&ui, "STATUS\t1\t-\t-\t-\t0\t-\tPackage checked\t-\tperm:0:0\trecv:1:3");
    CHECK(ui.screen == nbt::gui::Progress && ui.receiving && view(&ui).stepProgress == 33);
    /* The next one: its download from the start. */
    progress = "PROGRESS\t1\t0";
    poll_status(&ui, "STATUS\t7\t-\t-\t-\t0\t-\tReceiving the package\t-\tperm:0:0\trecv:1:3");
    CHECK(view_contains(&ui, "Update 2 of 3") && view(&ui).stepProgress == 33);
    progress = "PROGRESS\t1\t50";
    poll_status(&ui, "STATUS\t7\t-\t-\t-\t0\t-\tReceiving the package\t-\tperm:0:0\trecv:1:3");
    CHECK(view(&ui).stepProgress == 50 && view(&ui).progress == 25);
    poll_status(&ui, "STATUS\t1\t-\t-\t-\t0\t-\tsignature invalid\t-\tperm:0:0\trecv:2:3");
    CHECK(ui.screen == nbt::gui::Progress && ui.receiving && view_contains(&ui, "Update 2 of 3"));
    poll_status(&ui, "STATUS\t7\t-\t-\t-\t0\t-\tReceiving the package\t-\tperm:0:0\trecv:2:3");
    progress = "PROGRESS\t0\t0";
    poll_status(&ui, "STATUS\t2\t-\t-\t-\t0\t" DIGEST_A
                     "\tPackage verified; approve in iDrive\t-\tperm:0:0\tbatch:2");
    CHECK(ui.screen == nbt::gui::Review && ui.inBatch() && ui.itemCount() == 1);
    exchange(&ui, "BATCH",
             "BATCH\t3\ttest|v1|v2|0|-|kept\tother|v1|v2|4|-|kept"
             "\tgauges|-|-|0|-|left:signature invalid");
    v = view(&ui);
    CHECK(!strcmp(v.title, "Update all: 2 updates") && v.itemCount == 4 && v.focus == 0 &&
          !strcmp(v.items[0], "Cancel") && !strcmp(v.items[1], "Install all 2") &&
          !strcmp(v.items[2], "test") && !strcmp(v.itemValue[2], "v1 \xE2\x80\x93 v2") &&
          !strcmp(v.items[3], "other") && !strcmp(v.itemValue[3], "v1 \xE2\x80\x93 v2") &&
          lines_contain(&ui, "gauges not checked: signature invalid") &&
          lines_contain(&ui, "other: new permissions"));
    press(&ui, nbt::gui::KeyDown, 1);
    press(&ui, nbt::gui::KeyDown, 1); /* a package's row does nothing */
    press(&ui, nbt::gui::KeySelect, 1);
    CHECK(ui.screen == nbt::gui::Review && !ui.queued);
    press(&ui, nbt::gui::KeyUp, 1); /* Install all 2 */
    press(&ui, nbt::gui::KeySelect, 1);
    CHECK(ui.screen == nbt::gui::Progress);
    exchange(&ui, "APPROVE " DIGEST_A " normal", "OK installing");
    CHECK(!strcmp(view(&ui).title, "Update all: 2 updates") &&
          !strcmp(view(&ui).stepLabel, "Install (2/2)") && view(&ui).progress == 50);
    progress = "PROGRESS\t2\t50";
    poll_status(&ui, "STATUS\t3\ttest\tv1\tv2\t0\t" DIGEST_A
                     "\tInstalling update\t-\tperm:0:0\trun:1:2");
    CHECK(ui.screen == nbt::gui::Progress && view_contains(&ui, "Installing test v2") &&
          view_contains(&ui, "Update 1 of 2"));
    poll_status(&ui, "STATUS\t3\ttest\tv1\tv2\t0\t" DIGEST_A
                     "\tInstalling update\t-\tperm:0:0\trun:1:2");
    v = view(&ui);
    CHECK(!strcmp(v.title, "Update all: 2 updates") && v.stepProgress == 15 && v.progress == 57);
    progress = "PROGRESS\t0\t0";
    poll_status(&ui,
                "STATUS\t3\tother\tv1\tv2\t0\t" DIGEST_A "\tChecking health\t-\tperm:0:0\trun:2:2");
    CHECK(ui.screen == nbt::gui::Progress && view_contains(&ui, "Installing other v2") &&
          view_contains(&ui, "Update 2 of 2"));
    poll_status(&ui, "STATUS\t5\t-\t-\t-\t0\t-\tNot installed: other\t-\tperm:0:0\tbatch:2:1");
    CHECK(ui.screen == nbt::gui::Result && view_contains(&ui, "1 of 2 updates installed") &&
          view_contains(&ui, "other") && !ui.inBatch());
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "LIST", "APPS\t3\tgauges\tother\ttest");
    exchange(&ui, "RUNNING status", "RUNNING\t0");
    idle(&ui);

    /* Back on the review leaves the batch. */
    menuStatus = "STATUS\t2\t-\t-\t-\t0\t" DIGEST_A
                 "\tPackage verified; approve in iDrive\t-\tperm:0:0\tbatch:1";
    now += nbt::gui::kPollMs;
    exchange(&ui, "RUNNING status", "RUNNING\t0");
    menuStatus = "STATUS\t0\t-\t-\t-\t0\t-\tIdle";
    CHECK(ui.screen == nbt::gui::Review && ui.inBatch());
    exchange(&ui, "BATCH", "BATCH\t1\tmanager|v1|v2|0|-|kept");
    CHECK(view_contains(&ui, "NBT Manager") &&
          !strcmp(view(&ui).itemValue[2], "v1 \xE2\x80\x93 v2") && view(&ui).focus == 0);
    press(&ui, nbt::gui::KeyBack, 1);
    exchange(&ui, "CANCEL", "OK");
    CHECK(ui.screen == nbt::gui::Apps && view_contains(&ui, "Update rejected"));

    /* Malformed batch fields are protocol errors. */
    nbt::gui::WorkerStatus parsed;
    CHECK(nbt::gui::ReplyParser::parseStatus(
              "STATUS\t2\t-\t-\t-\t0\t" DIGEST_A "\tm\t-\tperm:0:0\tbatch:0", parsed) == -1);
    CHECK(nbt::gui::ReplyParser::parseStatus(
              "STATUS\t2\ttest\tv1\tv2\t0\t" DIGEST_A "\tm\t-\tperm:0:0\tbatch:1", parsed) == -1);
    CHECK(nbt::gui::ReplyParser::parseStatus("STATUS\t4\t-\t-\t-\t0\t-\tm\t-\tperm:0:0\tbatch:2:3",
                                             parsed) == -1);
    CHECK(nbt::gui::ReplyParser::parseStatus("STATUS\t5\t-\t-\t-\t0\t-\tm\t-\tperm:0:0\tbatch:0:0",
                                             parsed) == 0 &&
          parsed.batchDone);
    CHECK(nbt::gui::ReplyParser::parseStatus("STATUS\t1\t-\t-\t-\t0\t-\tm\t-\tperm:0:0\trecv:4:3",
                                             parsed) == -1);
    CHECK(nbt::gui::ReplyParser::parseStatus("STATUS\t1\t-\t-\t-\t0\t-\tm\t-\tperm:0:0\trecv:0:0",
                                             parsed) == -1);
    CHECK(nbt::gui::ReplyParser::parseStatus("STATUS\t7\t-\t-\t-\t0\t-\tm\t-\tperm:0:0\trecv:2:3",
                                             parsed) == 0 &&
          parsed.recvDone == 2 && parsed.recvTotal == 3);
    CHECK(nbt::gui::ReplyParser::parseBatch(ui, "BATCH\t1\ttest|v1|v2|0|-|bogus") == -1);
    CHECK(nbt::gui::ReplyParser::parseBatch(ui, "BATCH\t1\ttest|v1|v2|0|-") == -1);
    CHECK(nbt::gui::ReplyParser::parseBatch(ui, "BATCH\t0") == 0 && !ui.batch.count);
}

/* A paired phone's upload shows from its first byte: the install screen with
 * its download, then the review; a failed or broken upload says so. */
static void test_upload_progress(void) {
    UiController ui;
    loaded(&ui, "APPS\t1\ttest", "RUNNING\t0");
    menuStatus = "STATUS\t7\t-\t-\t-\t0\t-\tReceiving the package";
    progress = "PROGRESS\t1\t40";
    now += nbt::gui::kPollMs;
    exchange(&ui, "RUNNING status", "RUNNING\t0");
    menuStatus = "STATUS\t0\t-\t-\t-\t0\t-\tIdle";
    CHECK(ui.screen == nbt::gui::Progress && ui.receiving && ui.updating());
    UiView v = view(&ui);
    CHECK(view_contains(&ui, "Receiving a package") && v.progress == 13 && v.stepProgress == 40 &&
          !strcmp(v.stepLabel, "Receive (1/3)") && v.itemCount == 0);
    progress = "PROGRESS\t1\t90";
    poll_status(&ui, "STATUS\t7\t-\t-\t-\t0\t-\tReceiving the package");
    CHECK(view(&ui).stepProgress == 90 && view(&ui).progress == 30);
    /* Named once its manifest is in, and for as long as it is checked. */
    CHECK(v.installCard && !v.installVersion[0] && v.installCount == 3);
    poll_status(&ui, "STATUS\t7\ttest\tv1\tv2\t0\t-\tReceiving the package");
    v = view(&ui);
    CHECK(v.installCard && !strcmp(v.installName, "test") && !strcmp(v.title, "Installing") &&
          !strcmp(v.installVersion, "v1 \xE2\x80\x93 v2") && v.installCount == 3);
    progress = "PROGRESS\t1\t100";
    poll_status(&ui, "STATUS\t1\t-\t-\t-\t0\t-\tChecking the package");
    CHECK(view_contains(&ui, "Checking the package") && view(&ui).stepProgress == 100 &&
          !strcmp(view(&ui).installName, "test"));
    /* A first install has no health check: two steps. */
    poll_status(&ui,
                "STATUS\t2\tfresh\t-\tv1\t1\t" DIGEST_A "\tPackage verified; approve in iDrive");
    CHECK(ui.screen == nbt::gui::Review && !ui.receiving && !strcmp(ui.app, "fresh"));
    press(&ui, nbt::gui::KeyUp, 1);
    press(&ui, nbt::gui::KeySelect, 1);
    CHECK(ui.screen == nbt::gui::Progress);
    exchange(&ui, "APPROVE " DIGEST_A " normal", "OK installing");
    progress = "PROGRESS\t2\t30";
    exchange(&ui, "STATUS", "STATUS\t3\tfresh\t-\tv1\t1\t" DIGEST_A "\tInstalling application");
    v = view(&ui);
    CHECK(!strcmp(v.stepLabel, "Unpack (2/2)") && v.progress == 65 && v.stepProgress == 30);
    progress = "PROGRESS\t0\t0";
    poll_status(&ui, "STATUS\t4\tfresh\tv1\t-\t0\t-\tApplication installed");
    CHECK(ui.screen == nbt::gui::Result);
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "LIST", "APPS\t2\tfresh\ttest");
    exchange(&ui, "RUNNING status", "RUNNING\t0");

    /* Refused once received: its reason. */
    menuStatus = "STATUS\t7\t-\t-\t-\t0\t-\tReceiving the package";
    progress = "PROGRESS\t1\t5";
    now += nbt::gui::kPollMs;
    exchange(&ui, "RUNNING status", "RUNNING\t0");
    menuStatus = "STATUS\t0\t-\t-\t-\t0\t-\tIdle";
    CHECK(ui.screen == nbt::gui::Progress);
    poll_status(&ui, "STATUS\t5\t-\t-\t-\t0\t-\tPackage rejected: this package needs a newer "
                     "NBT Manager: update NBT Manager first");
    CHECK(ui.screen == nbt::gui::Result && view_contains(&ui, "Upload rejected") &&
          lines_contain(&ui, "needs a newer NBT Manager"));
    idle(&ui); /* no CANCEL: it would stop the phone's next package */
    poll_status(&ui, "STATUS\t5\t-\t-\t-\t0\t-\tupload incomplete");
    CHECK(lines_contain(&ui, "needs a newer NBT Manager")); /* a result keeps its text */
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "LIST", "APPS\t2\tfresh\ttest");
    exchange(&ui, "RUNNING status", "RUNNING\t0");

    /* The phone stopped sending it. */
    menuStatus = "STATUS\t7\t-\t-\t-\t0\t-\tReceiving the package";
    now += nbt::gui::kPollMs;
    exchange(&ui, "RUNNING status", "RUNNING\t0");
    menuStatus = "STATUS\t0\t-\t-\t-\t0\t-\tIdle";
    poll_status(&ui, "STATUS\t0\t-\t-\t-\t0\t-\tIdle");
    CHECK(ui.screen == nbt::gui::Result && view_contains(&ui, "Upload interrupted"));
    progress = "PROGRESS\t0\t0";

    /* A garbled PROGRESS is a protocol error, as any reply. */
    UiController broken;
    loaded(&broken, "APPS\t1\ttest", "RUNNING\t0");
    unsigned step = 0, percent = 0;
    CHECK(nbt::gui::ReplyParser::parseProgress("PROGRESS\t4\t100", step, percent) == 0 &&
          step == 4 && percent == 100);
    CHECK(nbt::gui::ReplyParser::parseProgress("PROGRESS\t5\t0", step, percent) == -1);
    CHECK(nbt::gui::ReplyParser::parseProgress("PROGRESS\t1\t101", step, percent) == -1);
    CHECK(nbt::gui::ReplyParser::parseProgress("PROGRESS\t1", step, percent) == -1);
    CHECK(nbt::gui::ReplyParser::parseProgress("PROGRESS\t1\t-1", step, percent) == -1);
}

/* An older version installs as any other: Reject and Install only, Install
 * approves at once (the worker takes any sequence). */
static void test_older_and_reject(void) {
    UiController ui;
    char reply[256];
    loaded(&ui, "APPS\t2\tdemo\ttest", "RUNNING\t0");
    open_session(&ui, "SESSION lo 0", "SESSION\t127.0.0.1:4567");
    exchange(&ui, "STATUS", "STATUS\t1\t-\t-\t-\t0\t-\tReady for upload");
    idle(&ui);
    snprintf(reply, sizeof(reply),
             "STATUS\t2\ttest\tv3\tv2\t2\t%s\tPackage verified; approve in iDrive", DIGEST_A);
    poll_status(&ui, reply);
    CHECK(ui.screen == nbt::gui::Review && view_contains(&ui, "v3 \xE2\x80\x93 v2"));
    CHECK(view(&ui).itemCount == 2 && ui.itemCount() == 2 &&
          !strcmp(view(&ui).items[0], "Cancel") && !strcmp(view(&ui).items[1], "Install"));
    press(&ui, nbt::gui::KeyUp, 1);
    press(&ui, nbt::gui::KeyUp, 0); /* no third item */
    CHECK(ui.focus == 1);
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "APPROVE " DIGEST_A " normal", "ERR install"); /* rejected by the worker */
    CHECK(ui.screen == nbt::gui::Result && view_contains(&ui, "Installation failed"));
    exchange(&ui, "STATUS", "STATUS\t5\ttest\tv1\t-\t0\t-\tCandidate failed; restored");
    CHECK(view_contains(&ui, "restored"));

    verified_review(&ui, DIGEST_A);
    press(&ui, nbt::gui::KeySelect, 1); /* Reject has default focus */
    CHECK(ui.screen == nbt::gui::Apps && ui.focus == 2 && view_contains(&ui, "rejected"));
    exchange(&ui, "CANCEL", "OK");
    idle(&ui);

    verified_review(&ui, DIGEST_A);
    press(&ui, nbt::gui::KeyBack, 1);
    exchange(&ui, "CANCEL", "OK");
}

static void test_package_change_requires_new_review(void) {
    UiController ui;
    char command[nbt::gui::kCommandMax];
    unsigned timeout;
    verified_review(&ui, DIGEST_A);
    press(&ui, nbt::gui::KeyUp, 1); /* on Install */
    poll_status(&ui,
                "STATUS\t2\ttest\tv1\tv3\t3\t" DIGEST_B "\tPackage verified; approve in iDrive");
    CHECK(ui.screen == nbt::gui::Review && ui.focus == 0 && !strcmp(ui.review.digest, DIGEST_B));
    CHECK(view_contains(&ui, "v1 \xE2\x80\x93 v3")); /* the review shows the new package */
    /* Another application's package ends the review. */
    poll_status(&ui,
                "STATUS\t2\tdemo\tv1\tv3\t3\t" DIGEST_B "\tPackage verified; approve in iDrive");
    CHECK(ui.screen == nbt::gui::Result);
    exchange(&ui, "CANCEL", "OK");

    /* A reply that arrives while the user confirms must cancel the approval. */
    verified_review(&ui, DIGEST_A);
    press(&ui, nbt::gui::KeyUp, 1);
    now += nbt::gui::kPollMs;
    CHECK(nextRequest(&ui, now, command, sizeof(command), &timeout) == 1 &&
          !strcmp(command, "STATUS"));
    press(&ui, nbt::gui::KeySelect, 0); /* busy while the poll is outstanding */
    CHECK(replyUi(&ui, "STATUS\t0\t-\t-\t-\t0\t-\tSession closed", now) == 0);
    CHECK(ui.screen == nbt::gui::Result);
    exchange(&ui, "CANCEL", "OK");
    idle(&ui);

    /* Confirmation re-checks the last reported package. */
    verified_review(&ui, DIGEST_A);
    press(&ui, nbt::gui::KeyUp, 1);
    strcpy(ui.status.digest, DIGEST_B);
    press(&ui, nbt::gui::KeySelect, 1);
    CHECK(ui.screen == nbt::gui::Review && !strcmp(ui.review.digest, DIGEST_B));
    idle(&ui);
    press(&ui, nbt::gui::KeyUp, 1);
    ui.status.state = 0;
    press(&ui, nbt::gui::KeySelect, 1);
    CHECK(ui.screen == nbt::gui::Apps && view_contains(&ui, "Session ended"));
    exchange(&ui, "CANCEL", "OK");
}

static void test_pairing_exits(void) {
    UiController ui;
    CHECK(initUi(&ui, "uap0", 8080) == 0);
    exchange(&ui, "LIST", "APPS\t1\ttest");
    exchange(&ui, "RUNNING status", "RUNNING\t0");
    open_session(&ui, "SESSION uap0 8080", "ERR network-unavailable");
    CHECK(ui.screen == nbt::gui::Apps && view_contains(&ui, "Wi-Fi"));
    open_session(&ui, "SESSION uap0 8080", "SESSION\t10.0.0.1:8080");
    exchange(&ui, "STATUS",
             "STATUS\t5\t-\t-\t-\t0\t-\tPackage rejected: not an NBT Manager package");
    CHECK(ui.screen == nbt::gui::Result && view_contains(&ui, "Upload rejected") &&
          view_contains(&ui, "not an NBT"));
    CHECK(!ui.hasWifi() && !ui.host[0]);
    exchange(&ui, "CANCEL", "OK");
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "LIST", "APPS\t1\ttest");
    exchange(&ui, "RUNNING status", "RUNNING\t0");
    open_session(&ui, "SESSION uap0 8080", "SESSION\t10.0.0.1:8080");
    press(&ui, nbt::gui::KeyBack, 1);
    CHECK(ui.screen == nbt::gui::Apps && ui.focus == 1 && !ui.hasWifi());
    exchange(&ui, "CANCEL", "OK");
    /* What ended it is a dialog: BACK closes it, then the manager. */
    CHECK(view(&ui).modal.shown);
    press(&ui, nbt::gui::KeyBack, 1);
    CHECK(!wantsExit(&ui) && !view(&ui).modal.shown);
    press(&ui, nbt::gui::KeyBack, 1);
    CHECK(wantsExit(&ui));
}

/* The car's Wi-Fi Direct group comes first: its Wi-Fi code, then the link. */
static void test_pairing_wifi(void) {
    UiController ui;
    char text[256];
    loaded(&ui, "APPS\t1\ttest", "RUNNING\t0");
    pair_from_settings(&ui, "SESSION\t172.16.222.1:8080\tDIRECT-03-BMW34567\tk3;Z:9,x\\Q");
    CHECK(ui.hasWifi());
    exchange(&ui, "PHONE OPEN", "OK"); /* straight to the code, no waiting screen */
    CHECK(ui.screen == nbt::gui::Pairing && view_contains(&ui, "Scan this Wi-Fi code"));
    CHECK(pairingLink(&ui, text, sizeof(text)) == 0 &&
          !strcmp(text, "WIFI:T:WPA;S:DIRECT-03-BMW34567;P:k3\\;Z\\:9\\,x\\\\Q;;"));
    CHECK(!view_contains(&ui, "k3;Z") && !view_contains(&ui, "install link"));
    ui.queued = nbt::gui::R_PHONE_STATUS;
    Request request;
    CHECK(ui.nextRequest(now, request) == 1);
    CHECK(!strcmp(request.command, "PHONE STATUS"));
    CHECK(ui.reply("PHONE\tpair\t0123456789abcdef0123456789abcdef\tPixel\t123456", now) == 0);
    CHECK(ui.screen == nbt::gui::PhoneConfirm && ui.focus == 0 && view_contains(&ui, "123 456"));
    CHECK(!strcmp(view(&ui).code, "123 456")); /* drawn large, as on the phone */
    CHECK(!ui.hasWifi() && pairingLink(&ui, text, sizeof(text)) == -1);
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "PHONE NO 0123456789abcdef0123456789abcdef", "OK cancelled");
    CHECK(ui.screen == nbt::gui::Result && view_contains(&ui, "Request rejected"));
    exchange(&ui, "CANCEL", "OK");
}

/* Connection Wi-Fi only / USB only / Off: Add Phone hides the forbidden
 * method (and Release USB without USB) and says which mode is set; a worker
 * refusal names the mode instead of "USB busy" / "Wi-Fi unavailable". */
static void test_pairing_connection_mode(void) {
    const struct {
        const char *value;
        const char *items[4];
        size_t count;
        const char *line;
    } modes[] = {{"wifi", {"Wi-Fi"}, 1, "Connection is set to Wi-Fi only"},
                 {"usb", {"USB", "Release USB"}, 2, "Connection is set to USB only"},
                 {"off", {"Back"}, 1, "Connection is set to off"}};
    for (size_t m = 0; m < sizeof(modes) / sizeof(modes[0]); ++m) {
        UiController ui;
        loaded(&ui, "APPS\t1\ttest", "RUNNING\t0");
        while (ui.focus < ui.appCount) {
            press(&ui, nbt::gui::KeyDown, 1);
        }
        press(&ui, nbt::gui::KeySelect, 1);
        char reply[256];
        snprintf(reply, sizeof(reply),
                 "SETTINGS\t1\trestart\tconnection|Connection|%s|auto,wifi,usb,off",
                 modes[m].value);
        exchange(&ui, "SETTINGS manager live", reply);
        open_entry(&ui, nbt::gui::EntryPair);
        press(&ui, nbt::gui::KeySelect, 1);
        CHECK(ui.screen == nbt::gui::PairMethod);
        UiView v = view(&ui);
        CHECK(v.itemCount == modes[m].count);
        for (size_t i = 0; i < modes[m].count; ++i) {
            CHECK(!strcmp(v.items[i], modes[m].items[i]));
        }
        CHECK(view_contains(&ui, modes[m].line));
    }
    /* A unit whose USB the manager does not reach offers Wi-Fi alone. */
    nbt::platform::selectUnit(nbt::platform::kEntryNav2);
    {
        UiController ui;
        loaded(&ui, "APPS\t1\ttest", "RUNNING\t0");
        manager_settings(&ui);
        open_entry(&ui, nbt::gui::EntryPair);
        press(&ui, nbt::gui::KeySelect, 1);
        const UiView v = view(&ui);
        CHECK(ui.screen == nbt::gui::PairMethod && v.itemCount == 1);
        CHECK(!strcmp(v.items[0], "Wi-Fi"));
        /* ...and says why there is no USB row. */
        CHECK(view_contains(&ui, "USB pairing is not available on this head unit"));
        press(&ui, nbt::gui::KeySelect, 1);
        CHECK(!ui.phoneUsb);
    }
    nbt::platform::selectUnit(nbt::platform::kEvo);
    {
        UiController ui;
        loaded(&ui, "APPS\t1\ttest", "RUNNING\t0");
        manager_settings(&ui);
        open_entry(&ui, nbt::gui::EntryPair);
        press(&ui, nbt::gui::KeySelect, 1);
        CHECK(ui.screen == nbt::gui::PairMethod && !view_contains(&ui, "USB pairing is not"));
    }
    /* The worker's refusal, when the mode changed under the GUI. */
    UiController ui;
    loaded(&ui, "APPS\t1\ttest", "RUNNING\t0");
    pair_from_settings(&ui, "ERR connection-usb");
    CHECK(ui.screen == nbt::gui::Result && view_contains(&ui, "Connection is set to USB only"));
}

/* SETUP once the list shows; a replaced plugin asks to restart iDrive, Later focused. */
static void test_setup_and_idrive_restart(void) {
    UiController ui;
    Request request;
    CHECK(initUi(&ui, "lo", 0) == 0);
    exchange(&ui, "LIST", "APPS\t1\ttest");
    CHECK(ui.nextRequest(now, request) == 1 && !strcmp(request.command, "RUNNING status"));
    CHECK(ui.reply("RUNNING\t0", now) == 0 && ui.screen == nbt::gui::Apps);
    /* SETUP at once, before any other request: the menu is busy until it answers. */
    CHECK(ui.queued == nbt::gui::R_SETUP && view(&ui).busy);
    press(&ui, nbt::gui::KeySelect, 0);
    CHECK(ui.nextRequest(now, request) == 1 && !strcmp(request.command, "SETUP"));
    CHECK(request.timeoutMs >= 60000u && view(&ui).busy);
    CHECK(ui.reply("SETUP\ttrial", now) == 0 && ui.screen == nbt::gui::Apps);
    /* On trial: the list shows the check in a modal, its progress over the health check,
     * and holds the menu: no key does anything. */
    UiView checking = view(&ui);
    CHECK(checking.modal.shown && !strcmp(checking.modal.title, "Updating NBT Manager") &&
          strstr(checking.modal.text, "Checking version") && checking.modal.progress == 0);
    press(&ui, nbt::gui::KeyDown, 0);
    press(&ui, nbt::gui::KeySelect, 0);
    press(&ui, nbt::gui::KeyOption, 0);
    press(&ui, nbt::gui::KeyBack, 0);
    CHECK(!wantsExit(&ui) && !ui.queued && ui.focus == 0);
    now += nbt::gui::kPollMs;
    CHECK(ui.nextRequest(now, request) == 1 && !strcmp(request.command, "RUNNING status"));
    CHECK(ui.reply("RUNNING\t0", now) == 0);
    while (ui.nextRequest(now, request) == 1) { // the background phone and status polls
        CHECK(ui.reply(!strcmp(request.command, "PHONE STATUS") ? "PHONE\tnone"
                       : !strcmp(request.command, "SERVICES")   ? "SERVICES\t0"
                                                                : "STATUS\t0\t-\t-\t-\t0\t-\tIdle",
                       now) == 0);
    }
    now += nbt::gui::kTrialPollMs;
    ui.clockMs = now;
    CHECK(view(&ui).modal.shown && view(&ui).modal.progress > 0 && view(&ui).modal.progress < 100);
    CHECK(ui.nextRequest(now, request) == 1 && !strcmp(request.command, "SETUP"));
    CHECK(ui.reply("SETUP\ttrial", now) == 0 && ui.setupDue);
    now += nbt::gui::kTrialPollMs;
    CHECK(ui.nextRequest(now, request) == 1 && !strcmp(request.command, "SETUP"));
    CHECK(ui.reply("SETUP\tboth", now) == 0 && ui.screen == nbt::gui::RestartIdrive);
    CHECK(!ui.trialSinceMs && !view(&ui).modal.shown);
    UiView v = view(&ui);
    CHECK(!strcmp(v.title, "Restart head unit?") && v.focus == 0 && v.itemCount == 2 &&
          !strcmp(v.items[0], "Later") && !strcmp(v.items[1], "Restart head unit"));
    press(&ui, nbt::gui::KeySelect, 1); /* Later */
    CHECK(ui.screen == nbt::gui::Apps && !ui.queued);
    ui.go(nbt::gui::RestartIdrive);
    press(&ui, nbt::gui::KeyBack, 1);
    CHECK(ui.screen == nbt::gui::Apps && !ui.queued);
    ui.go(nbt::gui::RestartIdrive);
    press(&ui, nbt::gui::KeyDown, 1);
    press(&ui, nbt::gui::KeySelect, 1);
    /* Every restart applies the App shortcut names first (SETUP NAMES). */
    CHECK(ui.nextRequest(now, request) == 1 && !strcmp(request.command, "SETUP NAMES"));
    CHECK(ui.reply("SETUP\tcurrent", now) == 0);
    CHECK(ui.nextRequest(now, request) == 1 && !strcmp(request.command, "IDRIVE RESTART"));
    /* A dialog with no answer while the head unit goes down. */
    CHECK(ui.reply("OK", now) == 0 && ui.screen == nbt::gui::Restarting);
    UiView r = view(&ui);
    CHECK(r.modal.shown && !r.modal.itemCount && r.modal.progress == -1 && r.busy &&
          !strcmp(r.modal.title, "Restarting the head unit") &&
          !strcmp(r.modal.text, "The whole system restarts"));
    press(&ui, nbt::gui::KeySelect, 0);
    press(&ui, nbt::gui::KeyBack, 0);
    CHECK(ui.nextRequest(now + nbt::gui::kRestartGiveUpMs - 1, request) == 0 &&
          ui.screen == nbt::gui::Restarting);
    /* It did not go down within a minute: switch the car off and on. */
    CHECK(ui.nextRequest(now + nbt::gui::kRestartGiveUpMs, request) == 1 &&
          !strcmp(request.command, "STATUS") && ui.screen == nbt::gui::Result &&
          view_contains(&ui, "Cannot restart") &&
          view_contains(&ui, "Switch the car off and on instead"));
    CHECK(!strcmp(view(&ui).title, "Install or update")); /* not Tools (tools_ui.hpp) */
    /* Checked once per opening, apart from the retries during a trial. */
    CHECK(!ui.setupDue);
}

/* One bundled application through a self test run: started as START does,
 * followed in RUNNING (it is never in LIST), until it ends. */
static void self_test_app(UiController *ui, const char *app) {
    char start[64];
    snprintf(start, sizeof(start), "START %s", app);
    now += nbt::gui::kPollMs;
    exchange(ui, start, "OK screen");
    CHECK(ui->takeHandover() && ui->appRun == 1);
    now += nbt::gui::kPollMs;
    char running[80];
    snprintf(running, sizeof(running), "RUNNING\t1\t%s|Self test", app);
    exchange(ui, "RUNNING status", running);
    CHECK(ui->appRun == 2 && ui->targetRunning);
    now += nbt::gui::kPollMs;
    exchange(ui, "RUNNING status", "RUNNING\t0");
    CHECK(ui->appRun == 3 && ui->takeAppEnded() && !ui->appRun);
}

/* Settings > Self test (selftest_ui.hpp, docs/self-test.md): the worker
 * prepares the bundled applications, each runs on the panel in turn, the
 * module after its instruction, two questions, then what did not pass. */
static void test_self_test(void) {
    UiController ui;
    Request request;
    loaded(&ui, "APPS\t1\tdemo", "RUNNING\t0");
    press(&ui, nbt::gui::KeyDown, 1);
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "SETTINGS manager live", MANAGER_SETTINGS);
    open_entry(&ui, nbt::gui::EntrySelfTest);
    CHECK(ui.managerEntry(nbt::gui::EntrySelfTest) == 7 && view_contains(&ui, "Self test"));
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "SELFTEST LAST", "SELFTEST\tnone");
    UiView v = view(&ui);
    CHECK(ui.screen == nbt::gui::SelfTest && !strcmp(v.title, "Self test") && v.itemCount == 1 &&
          !strcmp(v.items[0], "Start the self test") && !view_contains(&ui, "Last test"));
    /* A malformed PREPARE reply is a protocol error, nothing runs. */
    press(&ui, nbt::gui::KeySelect, 1);
    CHECK(ui.nextRequest(now, request) == 1 && !strcmp(request.command, "SELFTEST PREPARE") &&
          request.timeoutMs == 60000);
    CHECK(ui.reply("SELFTEST\tready\tdemo", now) == -1);
    /* Asked from a paired phone (its phone page's button): started from the
     * list as from its own menu; not while an application has the panel. */
    UiController asked;
    loaded(&asked, "APPS\t1\tdemo", "RUNNING\t0");
    CHECK(nbt::gui::selfTestStartFromPhone(asked) && asked.screen == nbt::gui::SelfTestRun);
    CHECK(asked.nextRequest(now, request) == 1 && !strcmp(request.command, "SELFTEST PREPARE"));
    CHECK(!nbt::gui::selfTestStartFromPhone(asked)); // one at a time
    UiController shown;
    loaded(&shown, "APPS\t1\tdemo", "RUNNING\t0");
    shown.appRun = 2;
    CHECK(!nbt::gui::selfTestStartFromPhone(shown) && shown.screen == nbt::gui::Apps);
    /* Busy: back on its menu, saying so. */
    UiController busy;
    loaded(&busy, "APPS\t1\tdemo", "RUNNING\t0");
    press(&busy, nbt::gui::KeyDown, 1);
    press(&busy, nbt::gui::KeySelect, 1);
    exchange(&busy, "SETTINGS manager live", MANAGER_SETTINGS);
    open_entry(&busy, nbt::gui::EntrySelfTest);
    press(&busy, nbt::gui::KeySelect, 1);
    exchange(&busy, "SELFTEST LAST", "SELFTEST\t20\t1\t0\tmodule.controller|f|no turn in 15 s");
    CHECK(view(&busy).itemCount == 2 && view_contains(&busy, "Last test: 20 passed, 1 failed"));
    press(&busy, nbt::gui::KeySelect, 1);
    exchange(&busy, "SELFTEST PREPARE", "ERR busy");
    CHECK(busy.screen == nbt::gui::SelfTest &&
          view_contains(&busy, "NBT Manager is busy; try again in a moment"));
    /* An application running would hold the screen: stopped first (no
     * fault), then the preparation. */
    UiController held;
    loaded(&held, "APPS\t1\tdemo", "RUNNING\t1\tdemo");
    press(&held, nbt::gui::KeyDown, 1);
    press(&held, nbt::gui::KeySelect, 1);
    exchange(&held, "SETTINGS manager live", MANAGER_SETTINGS);
    open_entry(&held, nbt::gui::EntrySelfTest);
    press(&held, nbt::gui::KeySelect, 1);
    exchange(&held, "SELFTEST LAST", "SELFTEST\tnone");
    CHECK(view_contains(&held, "Running applications are stopped first"));
    press(&held, nbt::gui::KeySelect, 1);
    CHECK(held.screen == nbt::gui::SelfTestRun && view_contains(&held, "Stopping demo"));
    exchange(&held, "STOP demo", "OK");
    now += nbt::gui::kPollMs;
    exchange(&held, "RUNNING status", "RUNNING\t1\tdemo");
    now += nbt::gui::kPollMs;
    exchange(&held, "RUNNING status", "RUNNING\t0");
    CHECK(!held.stopping);
    exchange(&held, "SELFTEST PREPARE", "SELFTEST\tready\t");
    /* The whole run. */
    UiController run;
    loaded(&run, "APPS\t1\tdemo", "RUNNING\t0");
    press(&run, nbt::gui::KeyDown, 1);
    press(&run, nbt::gui::KeySelect, 1);
    exchange(&run, "SETTINGS manager live", MANAGER_SETTINGS);
    open_entry(&run, nbt::gui::EntrySelfTest);
    press(&run, nbt::gui::KeySelect, 1);
    exchange(&run, "SELFTEST LAST", "SELFTEST\tnone");
    press(&run, nbt::gui::KeySelect, 1);
    CHECK(run.screen == nbt::gui::SelfTestRun && view(&run).spinner && !view(&run).busy &&
          view_contains(&run, "Preparing the test applications..."));
    exchange(&run, "SELFTEST PREPARE",
             "SELFTEST\tready\tmanager-selftest-native,manager-selftest-guest,manager-selftest");
    /* The instruction first: then the three run with nothing to wait for. */
    now += nbt::gui::kPollMs;
    CHECK(run.nextRequest(now, request) == 0);
    v = view(&run);
    CHECK(!v.busy && v.itemCount == 1 && !strcmp(v.items[0], "Continue") &&
          view_contains(&run, "Next: colour bars and a rising tone") &&
          view_contains(&run, "Then turn and push") && view_contains(&run, "screen if fitted"));
    press(&run, nbt::gui::KeySelect, 1);
    self_test_app(&run, "manager-selftest-native");
    CHECK(view_contains(&run, "Test 1 of 3"));
    /* Followed closely, and the next one waits for the manager's surface
     * back on the panel (GuiSession sets managerPlacing). */
    CHECK(run.nextPollMs == now + nbt::gui::kSelfTestPollMs);
    run.managerPlacing = true;
    CHECK(run.nextRequest(now + nbt::gui::kSelfTestPollMs, request) == 0);
    run.managerPlacing = false;
    /* One that never shows: stopped without a fault, then the next. */
    now += nbt::gui::kPollMs;
    exchange(&run, "START manager-selftest-guest", "OK screen");
    CHECK(run.takeHandover());
    run.abortApp(nbt::gui::T_APP_NOT_SHOWN);
    CHECK(run.screen == nbt::gui::SelfTestRun && run.takeAppEnded() && !run.appRun);
    exchange(&run, "STOP manager-selftest-guest", "OK");
    now += nbt::gui::kPollMs;
    exchange(&run, "RUNNING status", "RUNNING\t1\tmanager-selftest-guest");
    now += nbt::gui::kPollMs;
    exchange(&run, "RUNNING status", "RUNNING\t0");
    CHECK(!run.stopping);
    /* The module next, at once: no second instruction. */
    self_test_app(&run, "manager-selftest");
    /* The two questions: Yes to the bars, No to the tone. */
    now += nbt::gui::kPollMs;
    CHECK(run.nextRequest(now, request) == 0 && run.screen == nbt::gui::SelfTestAsk);
    v = view(&run);
    CHECK(v.itemCount == 2 && !strcmp(v.items[0], "Yes") && !strcmp(v.items[1], "No") &&
          view_contains(&run, "red, green and blue bars"));
    press(&run, nbt::gui::KeySelect, 1);
    CHECK(view_contains(&run, "Did you hear a rising tone with no breaks?"));
    press(&run, nbt::gui::KeyDown, 1);
    press(&run, nbt::gui::KeySelect, 1);
    exchange(&run, "SELFTEST REPORT y n",
             "SELFTEST\t20\t2\t2\tyou.sound|f|no\tguest.start|f|no report"
             "\tmodule.diag|s|no gateway\tmodule.touch|s|no touch in 15 s");
    v = view(&run);
    CHECK(run.screen == nbt::gui::SelfTestResults && v.itemCount == 5 &&
          !strcmp(v.items[0], "your answer, sound") && !strcmp(v.itemValue[0], "failed: no") &&
          !strcmp(v.items[1], "guest, start") && !strcmp(v.itemValue[1], "failed: no report") &&
          !strcmp(v.items[2], "module, diagnostics") &&
          !strcmp(v.itemValue[2], "skipped: no gateway") &&
          !strcmp(v.items[3], "module, touch screen") &&
          !strcmp(v.itemValue[3], "skipped: no touch in 15 s") && !strcmp(v.items[4], "OK"));
    CHECK(view_contains(&run, "20 passed, 2 failed") &&
          view_contains(&run, "2 skipped: the car or the answer did not allow them"));
    CHECK(!strcmp(nbt::gui::screenName(run.screen), "self-test-results"));
    press(&run, nbt::gui::KeyBack, 1);
    CHECK(run.screen == nbt::gui::SelfTest && view(&run).itemCount == 2);
    /* One never seen running within 15 s: stopped, the panel taken back. */
    UiController slow;
    loaded(&slow, "APPS\t1\tdemo", "RUNNING\t0");
    press(&slow, nbt::gui::KeyDown, 1);
    press(&slow, nbt::gui::KeySelect, 1);
    exchange(&slow, "SETTINGS manager live", MANAGER_SETTINGS);
    open_entry(&slow, nbt::gui::EntrySelfTest);
    press(&slow, nbt::gui::KeySelect, 1);
    exchange(&slow, "SELFTEST LAST", "SELFTEST\tnone");
    press(&slow, nbt::gui::KeySelect, 1);
    exchange(&slow, "SELFTEST PREPARE", "SELFTEST\tready\tmanager-selftest-native");
    now += nbt::gui::kPollMs;
    exchange(&slow, "START manager-selftest-native", "OK screen");
    CHECK(slow.takeHandover());
    now += 16000;
    CHECK(slow.nextRequest(now, request) == 0 && slow.takeAppEnded());
    exchange(&slow, "STOP manager-selftest-native", "OK");
    now += nbt::gui::kPollMs;
    exchange(&slow, "RUNNING status", "RUNNING\t0");
    now += nbt::gui::kPollMs;
    CHECK(slow.nextRequest(now, request) == 0 && slow.screen == nbt::gui::SelfTestAsk);
    /* Malformed reports are refused whole. */
    nbt::gui::SelfTestState state = nbt::gui::SelfTestState();
    CHECK(!nbt::gui::selfTestParseReport(state, "SELFTEST\t1\t2"));
    CHECK(!nbt::gui::selfTestParseReport(state, "SELFTEST\t1\t2\t3\tnodot|f|x"));
    CHECK(!nbt::gui::selfTestParseReport(state, "SELFTEST\t1\t2\t3\ta.b|p|x"));
    CHECK(!nbt::gui::selfTestParseReport(state, "SELFTEST\t1\t2\t3\ta.b|f|\x01"));
    CHECK(!nbt::gui::selfTestParseReport(state, "SELFTEST\t1000\t2\t3"));
    CHECK(!nbt::gui::selfTestParseReady(state, "SELFTEST\tready\tdemo"));
    CHECK(!nbt::gui::selfTestParseReady(
        state, "SELFTEST\tready\tmanager-a,manager-b,manager-c,manager-d"));
    CHECK(nbt::gui::selfTestParseReady(state, "SELFTEST\tready\t") && !state.count);
}

/* Settings > Tools: restart the head unit, which asks first and sends the
 * existing IDRIVE RESTART, and Enable SSH, which asks and sends SSH ENABLE
 * (tools_ui.hpp). Both come back to Tools. */
static void test_tools_menu(void) {
    UiController ui;
    Request request;
    loaded(&ui, "APPS\t1\tdemo", "RUNNING\t0");
    press(&ui, nbt::gui::KeyDown, 1);
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "SETTINGS manager live", MANAGER_SETTINGS);
    CHECK(ui.managerEntry(nbt::gui::EntryTools) == 8); // after Status and Self test
    open_entry(&ui, nbt::gui::EntryTools);
    press(&ui, nbt::gui::KeySelect, 1);
    UiView v = view(&ui);
    CHECK(ui.screen == nbt::gui::Tools && !strcmp(v.title, "Tools") && v.itemCount == 2 &&
          !strcmp(v.items[0], "Restart head unit") && !strcmp(v.items[1], "Enable SSH"));
    CHECK(v.itemStyle[0] == nbt::gui::ItemAction && v.itemStyle[1] == nbt::gui::ItemAction);
    CHECK(!strcmp(nbt::gui::screenName(ui.screen), "tools"));
    /* BACK returns to Settings, on Tools. */
    press(&ui, nbt::gui::KeyBack, 1);
    CHECK(ui.screen == nbt::gui::Settings && ui.focus == ui.managerEntry(nbt::gui::EntryTools));
    /* Restart asks first, without the plugin update's lines, and Later comes back. */
    press(&ui, nbt::gui::KeySelect, 1);
    press(&ui, nbt::gui::KeySelect, 1);
    v = view(&ui);
    CHECK(ui.screen == nbt::gui::RestartIdrive && !strcmp(v.title, "Restart head unit?") &&
          v.focus == 0 && v.itemCount == 2 && !strcmp(v.items[0], "Later") &&
          !strcmp(v.items[1], "Restart head unit"));
    CHECK(v.lineCount == 1 && !strcmp(v.lines[0], "The whole system restarts, as car off/on"));
    press(&ui, nbt::gui::KeySelect, 1); /* Later */
    CHECK(ui.screen == nbt::gui::Tools && ui.focus == 0 && !ui.queued);
    /* Restart head unit sends the one restart request, the whole system's. */
    press(&ui, nbt::gui::KeySelect, 1);
    press(&ui, nbt::gui::KeyDown, 1);
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "SETUP NAMES", "SETUP\tplugin"); /* pending names applied first */
    CHECK(ui.nextRequest(now, request) == 1 && !strcmp(request.command, "IDRIVE RESTART"));
    /* While it runs, the question keeps the Tools wording. */
    CHECK(ui.screen == nbt::gui::RestartIdrive && view(&ui).lineCount == 1);
    CHECK(ui.reply("OK", now) == 0 && ui.screen == nbt::gui::Restarting &&
          view_contains(&ui, "Restarting the head unit") && !view(&ui).modal.itemCount);
    now += nbt::gui::kRestartGiveUpMs;
    CHECK(ui.nextRequest(now, request) == 0 && ui.screen == nbt::gui::Result &&
          !strcmp(view(&ui).title, "Tools") && view_contains(&ui, "Cannot restart"));
    CHECK(!ui.restartFromTools);
    /* Back to the list, then Settings > Tools > Enable SSH: asked first. */
    press(&ui, nbt::gui::KeySelect, 1); /* OK */
    exchange(&ui, "LIST", "APPS\t1\tdemo");
    exchange(&ui, "RUNNING status", "RUNNING\t0");
    CHECK(ui.screen == nbt::gui::Apps && ui.focus == 1); /* Settings, as after the result */
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "SETTINGS manager live", MANAGER_SETTINGS);
    open_entry(&ui, nbt::gui::EntryTools);
    press(&ui, nbt::gui::KeySelect, 1);
    press(&ui, nbt::gui::KeyDown, 1);
    press(&ui, nbt::gui::KeySelect, 1);
    v = view(&ui);
    CHECK(ui.screen == nbt::gui::SshConfirm && !strcmp(v.title, "Enable SSH?") && v.focus == 0 &&
          !strcmp(v.items[0], "No") && !strcmp(v.items[1], "Enable SSH"));
    CHECK(view_contains(&ui, "SSH, Telnet and qconn open as root to the car's network") &&
          view_contains(&ui, "On until the head unit restarts"));
    CHECK(!strcmp(nbt::gui::screenName(ui.screen), "ssh-confirm"));
    press(&ui, nbt::gui::KeySelect, 1); /* No */
    CHECK(ui.screen == nbt::gui::Tools && ui.focus == 1 && !ui.queued);
    press(&ui, nbt::gui::KeySelect, 1);
    press(&ui, nbt::gui::KeyDown, 1);
    press(&ui, nbt::gui::KeySelect, 1);
    CHECK(ui.nextRequest(now, request) == 1 && !strcmp(request.command, "SSH ENABLE"));
    CHECK(ui.reply("OK", now) == 0 && ui.screen == nbt::gui::Result &&
          !strcmp(view(&ui).title, "Tools") && view_contains(&ui, "SSH enabled") &&
          view_contains(&ui, "On until the head unit restarts"));
    /* A refusal says so. */
    ui.go(nbt::gui::SshConfirm);
    press(&ui, nbt::gui::KeyDown, 1);
    press(&ui, nbt::gui::KeySelect, 1);
    CHECK(ui.nextRequest(now, request) == 1 && !strcmp(request.command, "SSH ENABLE"));
    CHECK(ui.reply("ERR ssh", now) == 0 && ui.screen == nbt::gui::Result &&
          view_contains(&ui, "Cannot enable SSH"));
}

/* A manager update from a phone: named "NBT Manager". */
static void test_manager_update_review(void) {
    UiController ui;
    loaded(&ui, "APPS\t1\ttest", "RUNNING\t0");
    snprintf(ui.review.app, sizeof(ui.review.app), "manager");
    snprintf(ui.review.installed, sizeof(ui.review.installed), "v2");
    snprintf(ui.review.proposed, sizeof(ui.review.proposed), "v3");
    ui.go(nbt::gui::Review);
    UiView v = view(&ui);
    CHECK(!strcmp(v.title, "Review update") && view_contains(&ui, "NBT Manager") &&
          view_contains(&ui, "v2 \xE2\x80\x93 v3"));
    CHECK(v.itemCount == 2 && ui.itemCount() == 2 && !strcmp(v.items[0], "Cancel") &&
          !strcmp(v.items[1], "Install") && v.focus == 0);
}

/* The wait before an approved manager update ends once its phone knows. */
static void test_manager_update_waits_for_its_phone_only(void) {
    const uint64_t most = nbt::gui::kManagerRestartMs, read = nbt::gui::kManagerRestartReadMs,
                   leave = nbt::gui::kManagerRestartToldMs;
    const struct {
        uint64_t toldAt, dueAt;
    } cases[] = {{0, read}, {300, read}, {read, read + leave}, {1700, 1700 + leave}, {most, most}};
    CHECK(read + leave < most);
    for (const auto &c : cases) {
        UiController ui;
        loaded(&ui, "APPS\t1\ttest", "RUNNING\t0");
        nbt::gui::restartTold(ui, now); /* no update under way: nothing */
        CHECK(!ui.restart.dueMs && ui.screen == nbt::gui::Apps);
        nbt::gui::restartForUpdate(ui, "NBT Manager v3 starts in a moment");
        const uint64_t since = ui.restart.sinceMs;
        CHECK(ui.restart.dueMs == since + most);
        nbt::gui::restartTold(ui, since + c.toldAt);
        CHECK(ui.restart.dueMs == since + c.dueAt);
        CHECK(!ui.managerRestartDue(since + c.dueAt - 1) && ui.managerRestartDue(since + c.dueAt));
        nbt::gui::restartTold(ui, since + most); /* said again: never later */
        CHECK(ui.restart.dueMs == since + c.dueAt);
    }
    /* A head unit restart waits for no phone. */
    UiController unit;
    loaded(&unit, "APPS\t1\ttest", "RUNNING\t0");
    nbt::gui::restartHeadUnit(unit, 0);
    nbt::gui::restartTold(unit, now);
    CHECK(!unit.restart.dueMs && !unit.managerRestartDue(now + most));
}

/* The check of an update on trial is asked about as it ends, not at the next poll. */
static void test_trial_dialog_closes_as_the_check_ends(void) {
    UiController ui;
    Request request;
    loaded(&ui, "APPS\t1\ttest", "RUNNING\t0");
    ui.setupDue = 1;
    ui.queued = nbt::gui::R_SETUP;
    CHECK(ui.nextRequest(now, request) == 1 && !strcmp(request.command, "SETUP"));
    CHECK(ui.reply("SETUP\ttrial", now) == 0 && ui.trialSinceMs == now);
    const uint64_t since = now, end = since + nbt::gui::kTrialCheckMs;
    CHECK(nbt::gui::kTrialCheckMs > NBT_MANAGER_CHECK_MS && NBT_MANAGER_CHECK_MS == 5000u);
    unsigned asked = 0;
    uint64_t last = 0;
    for (; now <= end; now += 20) {
        while (ui.nextRequest(now, request) == 1) {
            const bool setup = !strcmp(request.command, "SETUP");
            asked += setup;
            last = setup ? now : last;
            CHECK(ui.reply(setup                                        ? "SETUP\ttrial"
                           : !strcmp(request.command, "RUNNING status") ? "RUNNING\t0"
                           : !strcmp(request.command, "PHONE STATUS")   ? "PHONE\tnone"
                           : !strcmp(request.command, "SERVICES")
                               ? "SERVICES\t0"
                               : "STATUS\t0\t-\t-\t-\t0\t-\tIdle",
                           now) == 0);
        }
    }
    CHECK(last >= end - 20 && last <= end && asked >= 3 && asked <= 6 && ui.trialSinceMs == since);
    /* Not over yet (a slow disk): asked again in a moment, then the dialog closes. */
    now = last + nbt::gui::kTrialLateMs;
    while (ui.nextRequest(now, request) == 1 && strcmp(request.command, "SETUP")) {
        CHECK(ui.reply(!strcmp(request.command, "RUNNING status") ? "RUNNING\t0"
                       : !strcmp(request.command, "PHONE STATUS") ? "PHONE\tnone"
                       : !strcmp(request.command, "SERVICES")     ? "SERVICES\t0"
                                                              : "STATUS\t0\t-\t-\t-\t0\t-\tIdle",
                       now) == 0);
    }
    CHECK(!strcmp(request.command, "SETUP") && ui.reply("SETUP\tlauncher", now) == 0);
    CHECK(!ui.trialSinceMs && view_contains(&ui, "is ready"));
}

/* An approved manager update shows 3 s at most in a dialog that takes no input, then
 * the GUI ends for the launcher to start it (NBT_MANAGER_GUI_EXIT_UPDATE). */
static void test_manager_update_restarts(void) {
    UiController ui;
    Request request;
    char reply[256], approve[128];
    loaded(&ui, "APPS\t1\ttest", "RUNNING\t0");
    open_session(&ui, "SESSION lo 0", "SESSION\t127.0.0.1:4567");
    exchange(&ui, "STATUS", "STATUS\t1\t-\t-\t-\t0\t-\tReady for upload");
    idle(&ui);
    snprintf(reply, sizeof(reply),
             "STATUS\t2\tmanager\tv2\tv3\t3\t%s\tPackage verified; approve in iDrive", DIGEST_A);
    poll_status(&ui, reply);
    CHECK(ui.screen == nbt::gui::Review && !strcmp(ui.app, "manager"));
    press(&ui, nbt::gui::KeyUp, 1);
    press(&ui, nbt::gui::KeySelect, 1);
    /* Download, then Move: its launcher does the rest once the GUI ended. */
    CHECK(ui.screen == nbt::gui::Progress && !strcmp(view(&ui).stepLabel, "Install (2/2)") &&
          view(&ui).progress == 50);
    snprintf(approve, sizeof(approve), "APPROVE %s normal", DIGEST_A);
    exchange(&ui, approve, "OK installing");
    CHECK(!ui.restart.dueMs);
    poll_status(&ui, "STATUS\t4\tmanager\tv3\t-\t0\t-\tNBT Manager v3 starts in a moment");
    /* A dialog over the list with no answer: nothing moves until the GUI ends
     * (holding BACK 5 s still closes it: GuiSession). */
    UiView v = view(&ui);
    CHECK(ui.screen == nbt::gui::Restarting && v.modal.shown && !v.modal.itemCount &&
          !strcmp(v.modal.title, "Updating NBT Manager") &&
          !strcmp(v.modal.text, "NBT Manager v3 starts in a moment") && v.modal.progress == 0);
    CHECK(!strcmp(nbt::gui::screenName(ui.screen), "restarting"));
    press(&ui, nbt::gui::KeyDown, 0);
    press(&ui, nbt::gui::KeySelect, 0);
    press(&ui, nbt::gui::KeyBack, 0);
    press(&ui, nbt::gui::KeyOption, 0);
    CHECK(!ui.home() && !ui.wantsExit() && !nbt::gui::selfTestStartFromPhone(ui));
    CHECK(ui.screen == nbt::gui::Restarting && !ui.queued && !ui.outstanding);
    CHECK(ui.restart.dueMs == now + nbt::gui::kManagerRestartMs);
    CHECK(!ui.managerRestartDue(now + nbt::gui::kManagerRestartMs - 1) &&
          ui.managerRestartDue(now + nbt::gui::kManagerRestartMs));
    /* Filled as its moment comes, with no request meanwhile. */
    CHECK(ui.nextRequest(now + nbt::gui::kManagerRestartMs / 2, request) == 0 &&
          view(&ui).modal.progress == 50);
    /* Still here long after (no launcher to end for): the result, as before. */
    now += nbt::gui::kManagerRestartMs + nbt::gui::kRestartGiveUpMs;
    CHECK(ui.nextRequest(now, request) == 0 && ui.screen == nbt::gui::Result &&
          view_contains(&ui, "Update ready") &&
          view_contains(&ui, "NBT Manager v3 starts in a moment") && ui.managerRestartDue(now));
    /* It stays until read: no installation's result, nothing closes it. */
    CHECK(view(&ui).countdown == -1 && !view(&ui).hint[0]);
    now += nbt::gui::kResultCloseMs;
    CHECK(ui.nextRequest(now, request) == 0 && ui.screen == nbt::gui::Result &&
          view_contains(&ui, "Update ready"));
}

/* After an App shortcut change the list asks "Restart head unit?": Restart
 * writes the entries' names (SETUP NAMES), then restarts; Later writes nothing. */
static void test_shortcut_names_question(void) {
    UiController ui;
    Request request;
    loaded(&ui, "APPS\t1\tdemo", "RUNNING\t0");
    ui.setupDue = 0;
    ui.renameDue = 1;
    now += nbt::gui::kPollMs;
    CHECK(ui.nextRequest(now, request) == 0 && ui.screen == nbt::gui::RestartIdrive &&
          ui.restartRename && !ui.renameDue);
    UiView v = view(&ui);
    CHECK(!strcmp(v.title, "Restart head unit?") && v.lineCount == 2 && v.focus == 0 &&
          !strcmp(v.lines[0], "The App shortcut entries take their applications' names") &&
          !strcmp(v.items[0], "Later") && !strcmp(v.items[1], "Restart head unit"));
    press(&ui, nbt::gui::KeySelect, 1); /* Later: nothing written, not asked again */
    CHECK(ui.screen == nbt::gui::Apps && !ui.queued && !ui.restartRename);
    now += nbt::gui::kPollMs;
    exchange(&ui, "RUNNING status", "RUNNING\t0");
    CHECK(ui.screen == nbt::gui::Apps);
    /* Restart: the names, then the restart and its dialog. */
    ui.renameDue = 1;
    now += nbt::gui::kPollMs;
    CHECK(ui.nextRequest(now, request) == 0 && ui.screen == nbt::gui::RestartIdrive);
    press(&ui, nbt::gui::KeyDown, 1);
    press(&ui, nbt::gui::KeySelect, 1);
    CHECK(ui.nextRequest(now, request) == 1 && !strcmp(request.command, "SETUP NAMES") &&
          request.timeoutMs == 120000);
    press(&ui, nbt::gui::KeyBack, 0); /* written meanwhile: no way back */
    CHECK(ui.screen == nbt::gui::RestartIdrive);
    CHECK(ui.reply("SETUP\tplugin", now) == 0 && ui.queued == nbt::gui::R_IDRIVE_RESTART);
    exchange(&ui, "IDRIVE RESTART", "OK");
    CHECK(ui.screen == nbt::gui::Restarting && view_contains(&ui, "Restarting the head unit"));
    /* An App shortcut starts its application meanwhile (Later chosen before): not in its place. */
    UiController starting;
    loaded(&starting, "APPS\t1\tdemo", "RUNNING\t0");
    starting.setupDue = 1;
    snprintf(starting.launching, sizeof(starting.launching), "demo");
    now += nbt::gui::kPollMs;
    CHECK(starting.nextRequest(now, request) == 1 && !strcmp(request.command, "SETUP"));
    CHECK(starting.reply("SETUP\tcurrent\tnames", now) == 0);
    CHECK(starting.screen == nbt::gui::Apps && starting.renameDue);
    now += nbt::gui::kPollMs;
    CHECK(starting.nextRequest(now, request) == 1 && starting.screen == nbt::gui::Apps);
    CHECK(starting.reply("RUNNING\t0", now) == 0);
    starting.launching[0] = 0;
    starting.queued = nbt::gui::R_NONE; /* a request of its own */
    starting.appRun = 2;                /* it still runs */
    CHECK(!nbt::gui::renameQuestionDue(starting, now));
    starting.appRun = 0;
    now += nbt::gui::kPollMs;
    CHECK(starting.nextRequest(now, request) == 0 && starting.screen == nbt::gui::RestartIdrive);
    /* Nothing to write (the names were already in): the restart chosen all the same. */
    UiController same;
    loaded(&same, "APPS\t1\tdemo", "RUNNING\t0");
    same.setupDue = 0;
    same.renameDue = 1;
    now += nbt::gui::kPollMs;
    CHECK(same.nextRequest(now, request) == 0);
    press(&same, nbt::gui::KeyDown, 1);
    press(&same, nbt::gui::KeySelect, 1);
    exchange(&same, "SETUP NAMES", "SETUP\tcurrent");
    CHECK(same.queued == nbt::gui::R_IDRIVE_RESTART);
    /* An update on trial: asked again later, nothing restarts. */
    UiController trial;
    loaded(&trial, "APPS\t1\tdemo", "RUNNING\t0");
    trial.setupDue = 0;
    trial.renameDue = 1;
    now += nbt::gui::kPollMs;
    CHECK(trial.nextRequest(now, request) == 0);
    press(&trial, nbt::gui::KeyDown, 1);
    press(&trial, nbt::gui::KeySelect, 1);
    exchange(&trial, "SETUP NAMES", "SETUP\ttrial");
    CHECK(trial.screen == nbt::gui::Result && trial.renameDue && !trial.queued &&
          view_contains(&trial, "Cannot restart"));
}

/* Settings > App shortcuts (shortcut_ui.hpp): the three entries, an entry's
 * page (No application, the applications, Move up, Move down), written at once
 * with SHORTCUTS SET; leaving after a change asks to restart, which names them. */
static void test_shortcuts_section(void) {
    UiController ui;
    Request request;
    loaded(&ui, "APPS\t2\tandroid-auto\tdoom", "RUNNING\t0");
    manager_settings(&ui);
    UiView v = view(&ui);
    CHECK(!strcmp(v.title, "Settings") && v.itemCount == 6 && !strcmp(v.items[0], "Display") &&
          !strcmp(v.items[4], "App shortcuts") && !strcmp(v.items[5], "Maintenance"));
    for (int i = 0; i < nbt::gui::SectionShortcuts; ++i) {
        press(&ui, nbt::gui::KeyDown, 1); /* the arrows step through the sections */
    }
    CHECK(ui.focus == nbt::gui::SectionShortcuts);
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "SHORTCUTS", "SHORTCUTS\tdoom\t\t");
    v = view(&ui);
    CHECK(ui.screen == nbt::gui::Shortcuts && !strcmp(v.title, "App shortcuts") &&
          v.itemCount == 3 && !strcmp(v.items[0], "Shortcut 1") &&
          !strcmp(v.itemValue[0], "Doom") && !strcmp(v.items[1], "Shortcut 2") &&
          !strcmp(v.itemValue[1], "none") && view_contains(&ui, "favourite"));
    /* Entry 2: Android Auto, from the list; Doom says where it is. */
    press(&ui, nbt::gui::KeyDown, 1);
    press(&ui, nbt::gui::KeySelect, 1);
    v = view(&ui);
    CHECK(ui.screen == nbt::gui::ShortcutPick && !strcmp(v.title, "App shortcut 2") &&
          v.itemCount == 3 && v.focus == 0 && !strcmp(v.items[0], "No application") &&
          !strcmp(v.items[1], "Android Auto") && !strcmp(v.items[2], "Doom") &&
          !strcmp(v.itemValue[2], "slot 1"));
    press(&ui, nbt::gui::KeyDown, 1);
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "SHORTCUTS SET doom android-auto -", "OK");
    v = view(&ui);
    CHECK(ui.screen == nbt::gui::Shortcuts && ui.focus == 1 && !strcmp(v.items[1], "Shortcut 2") &&
          !strcmp(v.itemValue[1], "Android Auto") && ui.shortcutsChanged);
    /* Its page now offers Move up and Move down; Move up swaps it with 1. */
    press(&ui, nbt::gui::KeySelect, 1);
    v = view(&ui);
    CHECK(v.itemCount == 5 && v.focus == 1 && !strcmp(v.items[1], "Android Auto") &&
          !strcmp(v.itemValue[1], "current") && !strcmp(v.items[3], "Move up") &&
          !strcmp(v.items[4], "Move down"));
    press(&ui, nbt::gui::KeyDown, 1);
    press(&ui, nbt::gui::KeyDown, 1);
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "SHORTCUTS SET android-auto doom -", "OK");
    CHECK(ui.screen == nbt::gui::Shortcuts && ui.focus == 0 &&
          !strcmp(view(&ui).items[0], "Shortcut 1") &&
          !strcmp(view(&ui).itemValue[0], "Android Auto"));
    /* Choosing Doom on entry 3 swaps it with entry 2. */
    press(&ui, nbt::gui::KeyDown, 1);
    press(&ui, nbt::gui::KeyDown, 1);
    press(&ui, nbt::gui::KeySelect, 1);
    press(&ui, nbt::gui::KeyDown, 1);
    press(&ui, nbt::gui::KeyDown, 1);
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "SHORTCUTS SET android-auto - doom", "OK");
    /* A refusal says so and keeps the entries. */
    press(&ui, nbt::gui::KeySelect, 1);
    press(&ui, nbt::gui::KeyUp, 1);
    press(&ui, nbt::gui::KeyUp, 1);
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "SHORTCUTS SET android-auto - -", "ERR settings");
    CHECK(!strcmp(view(&ui).toast, "Cannot save the setting") &&
          !strcmp(view(&ui).items[2], "Shortcut 3") && !strcmp(view(&ui).itemValue[2], "Doom"));
    /* Leaving after a change: Restart head unit? at once; Later goes back. */
    press(&ui, nbt::gui::KeyBack, 1);
    v = view(&ui);
    CHECK(ui.screen == nbt::gui::RestartIdrive && ui.restartRename &&
          !strcmp(v.lines[0], "The App shortcut entries take their applications' names"));
    press(&ui, nbt::gui::KeySelect, 1);
    CHECK(ui.screen == nbt::gui::SettingsSections && ui.focus == nbt::gui::SectionShortcuts);
    /* Unchanged this time: back to the sections without a question. */
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "SHORTCUTS", "SHORTCUTS\tandroid-auto\t\tdoom");
    press(&ui, nbt::gui::KeyBack, 1);
    CHECK(ui.screen == nbt::gui::SettingsSections);
    /* Restart: the names first, then the restart. */
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "SHORTCUTS", "SHORTCUTS\tandroid-auto\t\tdoom");
    press(&ui, nbt::gui::KeySelect, 1); /* entry 1's page opens on Android Auto */
    press(&ui, nbt::gui::KeyUp, 1);
    press(&ui, nbt::gui::KeySelect, 1); /* No application */
    exchange(&ui, "SHORTCUTS SET - - doom", "OK");
    press(&ui, nbt::gui::KeyBack, 1);
    press(&ui, nbt::gui::KeyDown, 1);
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "SETUP NAMES", "SETUP\tplugin");
    exchange(&ui, "IDRIVE RESTART", "OK");
    CHECK(ui.screen == nbt::gui::Restarting);
    /* Malformed lists are refused. */
    UiController bad;
    loaded(&bad, "APPS\t1\tdemo", "RUNNING\t0");
    manager_settings(&bad);
    bad.focus = nbt::gui::SectionShortcuts;
    press(&bad, nbt::gui::KeySelect, 1);
    CHECK(bad.nextRequest(now, request) == 1 && !strcmp(request.command, "SHORTCUTS"));
    CHECK(bad.reply("SHORTCUTS\tdoom\tdemo", now) == -1);
}

/* Every manager Settings section shows its rows only; Up and Down stay in it,
 * BACK goes to the sections, BACK again to the list. */
static void test_settings_sections(void) {
    UiController ui;
    loaded(&ui, "APPS\t1\tdemo", "RUNNING\t0");
    manager_settings(&ui);
    /* Each section says what it holds, at its row's right end. */
    UiView sections = view(&ui);
    CHECK(sections.depth == 1 && !strcmp(sections.itemValue[nbt::gui::SectionDisplay], "English") &&
          !strcmp(sections.itemValue[nbt::gui::SectionController], "Default") &&
          !strcmp(sections.itemValue[nbt::gui::SectionPhone], "Default") &&
          !strcmp(sections.itemValue[nbt::gui::SectionShortcuts], "Default") &&
          !strcmp(sections.itemValue[nbt::gui::SectionMaintenance], "dev"));
    {
        UiController on;
        loaded(&on, "APPS\t1\tdemo", "RUNNING\t0");
        press(&on, nbt::gui::KeyDown, 1);
        press(&on, nbt::gui::KeySelect, 1);
        exchange(&on, "SETTINGS manager live",
                 "SETTINGS\t3\trestart\tdebug_log|Debug log|on|off,on\tinvert|Invert knob|on|off,on"
                 "\trelease|Hand back controller|on|off,on");
        sections = view(&on);
        CHECK(!strcmp(sections.itemValue[nbt::gui::SectionController],
                      "Invert knob · Hand back controller") &&
              !strcmp(sections.itemValue[nbt::gui::SectionMaintenance], "dev · Debug log"));
    }
    const char *const kTitles[] = {"Display", "Controller", "Sound", "Pairing"};
    const size_t kRows[] = {1, 2, 0, 2}; // MANAGER_SETTINGS: no theme, audio or phone_open
    for (size_t i = 0; i < 4; ++i) {
        ui.focus = i;
        press(&ui, nbt::gui::KeySelect, 1);
        UiView v = view(&ui);
        CHECK(ui.screen == nbt::gui::Settings && !strcmp(v.title, kTitles[i]));
        CHECK(v.itemCount == kRows[i] && v.depth == 2);
        press(&ui, nbt::gui::KeyBack, 1);
        CHECK(ui.screen == nbt::gui::SettingsSections && ui.focus == i);
    }
    ui.focus = nbt::gui::SectionMaintenance;
    press(&ui, nbt::gui::KeySelect, 1);
    UiView v = view(&ui);
    CHECK(!strcmp(v.title, "Maintenance") && !strcmp(v.items[0], "Debug log") &&
          !strcmp(v.itemValue[0], "off") && !strcmp(v.items[1], "Status") &&
          !strcmp(v.items[2], "Self test") && !strcmp(v.items[3], "Tools") && v.focus == 0);
    press(&ui, nbt::gui::KeyUp, 1); /* the first row stays */
    CHECK(view(&ui).focus == 0);
    press(&ui, nbt::gui::KeyDown, 1);
    CHECK(view(&ui).focus == 1 && ui.focus == ui.managerEntry(nbt::gui::EntryStatus));
    press(&ui, nbt::gui::KeyBack, 1);
    press(&ui, nbt::gui::KeyBack, 1);
    exchange(&ui, "RUNNING status", "RUNNING\t0");
    CHECK(ui.screen == nbt::gui::Apps && ui.focus == 1);
}

/* Holding the push stops an application; a package sent meanwhile opens its
 * Review over the stop still under way, and the question answers keys (car
 * 0.17.1: the stop's "stopping" mark ignored them all). */
static void test_review_after_a_hold_stop(void) {
    UiController ui;
    char reply[256];
    loaded(&ui, "APPS\t1\tandroid-auto", "RUNNING\t1\tandroid-auto");
    open_session(&ui, "SESSION lo 0", "SESSION\t127.0.0.1:4567");
    exchange(&ui, "STATUS", "STATUS\t1\t-\t-\t-\t0\t-\tReady for upload");
    ui.go(nbt::gui::Apps);
    ui.stopping = 1; /* STOP android-auto answered OK: the stop is under way */
    snprintf(reply, sizeof(reply),
             "STATUS\t2\tdemo\t-\tv1\t1\t%s\tPackage verified; approve in iDrive", DIGEST_A);
    poll_status(&ui, reply);
    CHECK(ui.screen == nbt::gui::Review && !ui.stopping);
    press(&ui, nbt::gui::KeyUp, 1);
    press(&ui, nbt::gui::KeySelect, 1);
    CHECK(ui.screen == nbt::gui::Progress || ui.queued == nbt::gui::R_APPROVE ||
          ui.outstanding == nbt::gui::R_APPROVE);
}

/* A background USB listener must not turn a Wi-Fi user's main menu into a
 * recurring modal that consumes every push and prevents applications starting. */
static void test_idle_usb_does_not_block_menu(void) {
    UiController ui;
    loaded(&ui, "APPS\t1\tandroid-auto", "RUNNING\t0");
    CHECK(ui.screen == nbt::gui::Apps && !ui.phoneUsb && !view(&ui).modal.shown);
    for (unsigned i = 0; i < 3; ++i) {
        ui.queued = nbt::gui::R_PHONE_STATUS;
        Request request;
        CHECK(ui.nextRequest(now, request) == 1 && !strcmp(request.command, "PHONE STATUS"));
        CHECK(ui.reply("PHONE\tusb-wait", now) == 0);
        CHECK(ui.screen == nbt::gui::Apps && !view(&ui).modal.shown);
        CHECK(!ui.inputBusy());
    }
    // A previous USB selection does not turn later main-menu polls into a prompt.
    ui.phoneUsb = true;
    ui.queued = nbt::gui::R_PHONE_STATUS;
    Request background;
    CHECK(ui.nextRequest(now, background) == 1);
    CHECK(!ui.inputBusy());
    CHECK(ui.reply("PHONE\tusb-wait", now) == 0 && !view(&ui).modal.shown);
    press(&ui, nbt::gui::KeyDown, 1);
    CHECK(ui.focus == 1);
    press(&ui, nbt::gui::KeySelect, 1);
    CHECK(ui.queued == nbt::gui::R_SETTINGS);
}

/* PHONE STATUS's last field: the phone's link in the title row, on every screen. */
static void test_phone_link(void) {
    UiController ui;
    loaded(&ui, "APPS\t1\ttest", "RUNNING\t0");
    CHECK(view(&ui).phoneLink == nbt::gui::PhoneLinkUnknown); // nothing said yet: no icon
    const struct {
        const char *reply;
        int link;
    } cases[] = {{"PHONE\tnone\tlink=wifi", nbt::gui::PhoneLinkWifi},
                 {"PHONE\tbusy\tlink=usb", nbt::gui::PhoneLinkUsb},
                 {"PHONE\tnone\tlink=none", nbt::gui::PhoneLinkNone},
                 {"PHONE\tnone", nbt::gui::PhoneLinkNone}}; // an older worker: kept
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        ui.queued = nbt::gui::R_PHONE_STATUS;
        Request request;
        CHECK(ui.nextRequest(now, request) == 1 && !strcmp(request.command, "PHONE STATUS"));
        CHECK(ui.reply(cases[i].reply, now) == 0);
        CHECK(ui.phoneLink == cases[i].link && view(&ui).phoneLink == cases[i].link);
        CHECK(ui.screen == nbt::gui::Apps && !view(&ui).modal.shown);
    }
    CHECK(ui.phoneBusy == false);
    // The rest of the reply is read as before: a removal with the link after it.
    ui.queued = nbt::gui::R_PHONE_STATUS;
    Request pending;
    CHECK(ui.nextRequest(now, pending) == 1);
    CHECK(ui.reply("PHONE\tremove\t0123456789abcdef0123456789abcdef\tPixel\ttest\tlink=usb", now) ==
          0);
    CHECK(ui.screen == nbt::gui::Uninstall && !strcmp(ui.phoneApp, "test"));
    CHECK(view(&ui).phoneLink == nbt::gui::PhoneLinkUsb);
    // A link the GUI does not know: the reply is refused, the last link kept.
    ui.queued = nbt::gui::R_PHONE_STATUS;
    Request odd;
    CHECK(ui.nextRequest(now, odd) == 1);
    (void)ui.reply("PHONE\tnone\tlink=bluetooth", now);
    CHECK(ui.phoneLink == nbt::gui::PhoneLinkUsb);
}

static void test_usb_pairing(void) {
    UiController ui;
    loaded(&ui, "APPS\t1\ttest", "RUNNING\t0");
    manager_settings(&ui);
    open_entry(&ui, nbt::gui::EntryPair);
    press(&ui, nbt::gui::KeySelect, 1);
    CHECK(ui.screen == nbt::gui::PairMethod && !ui.hasWifi());
    CHECK(!strcmp(view(&ui).items[0], "USB") && !strcmp(view(&ui).items[1], "Wi-Fi"));
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "PHONE OPEN USB", "OK");
    CHECK(ui.screen == nbt::gui::Pairing && !ui.hasWifi());
    CHECK(view_contains(&ui, "Unlock your phone to continue"));
    char link[256];
    CHECK(pairingLink(&ui, link, sizeof(link)) == -1);
    ui.queued = nbt::gui::R_PHONE_STATUS;
    Request pending;
    CHECK(ui.nextRequest(now, pending) == 1 && !strcmp(pending.command, "PHONE STATUS"));
    CHECK(ui.reply("PHONE\tpair\t0123456789abcdef0123456789abcdef\tPixel\tusb", now) == 0);
    CHECK(ui.screen == nbt::gui::PhoneConfirm && !view(&ui).code[0]);
    CHECK(!strcmp(view(&ui).items[0], "No"));
    press(&ui, nbt::gui::KeyDown, 1);
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "PHONE YES 0123456789abcdef0123456789abcdef", "OK paired");
    CHECK(ui.screen == nbt::gui::Result && view_contains(&ui, "Phone paired"));
    exchange(&ui, "CANCEL", "OK");
    poll_status(&ui, "STATUS\t0\t-\t-\t-\t0\t-\tSession closed");
    CHECK(ui.screen == nbt::gui::Result && !view_contains(&ui, "Session"));

    /* The phone installs at once: its question takes over from the result. */
    poll_status(&ui, "STATUS\t2\ttest\tv3\tv2\t3\t" DIGEST_A "\tPackage verified");
    CHECK(ui.screen == nbt::gui::Review);
    press(&ui, nbt::gui::KeyUp, 1);
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "APPROVE " DIGEST_A " normal", "ERR busy");
    CHECK(ui.screen == nbt::gui::Result);
    exchange(&ui, "STATUS", "STATUS\t2\ttest\tv3\tv2\t3\t" DIGEST_A "\tPackage verified");
    poll_status(&ui, "STATUS\t2\ttest\tv3\tv2\t3\t" DIGEST_A "\tPackage verified");
    CHECK(ui.screen == nbt::gui::Result && view_contains(&ui, "Installation failed"));
    poll_status(&ui, "STATUS\t7\ttest\t-\t-\t0\t-\tReceiving the package");
    CHECK(ui.screen == nbt::gui::Progress && ui.receiving);
}

static void test_pairing_timeout(void) {
    UiController ui;
    loaded(&ui, "APPS\t1\ttest", "RUNNING\t0");
    pair_from_settings(&ui, "SESSION\t172.16.222.1:8080\tDIRECT-03-BMW\tpassphrase");
    exchange(&ui, "PHONE OPEN", "OK");
    CHECK(view_contains(&ui, "Closes in 60 s"));
    CHECK(view(&ui).countdown == 98 && view(&ui).depth == 4); // its bar, draining
    /* The once-a-second polls do not show the busy dots (seen in the car, dev43). */
    Request request;
    now += nbt::gui::kPollMs;
    CHECK(ui.nextRequest(now, request) == 1 && !strcmp(request.command, "STATUS"));
    CHECK(!view(&ui).busy);
    CHECK(ui.reply("STATUS\t1\t-\t-\t-\t0\t-\tReady for upload", now) == 0);
    CHECK(ui.nextRequest(now, request) == 1 && !strcmp(request.command, "PHONE STATUS"));
    CHECK(!view(&ui).busy);
    CHECK(ui.reply("PHONE\tnone", now) == 0 && ui.screen == nbt::gui::Pairing);
    now += nbt::gui::kPairingMs;
    exchange(&ui, "CANCEL", "OK");
    CHECK(ui.screen == nbt::gui::Apps && !ui.hasWifi() && !ui.host[0]);
    /* Without the car's Wi-Fi details there is no code to show. */
    UiController none;
    loaded(&none, "APPS\t1\ttest", "RUNNING\t0");
    pair_from_settings(&none, "SESSION\t127.0.0.1:4567");
    CHECK(none.screen == nbt::gui::Result && view_contains(&none, "Cannot pair a phone"));
    exchange(&none, "CANCEL", "OK");
}

/* A reply the GUI cannot read. To the driver's request (SESSION) it is fatal. To what the
 * GUI asks by itself the worker answered, so it stays (NBTFoundry/manager#18): the lists say
 * so with Retry, a STATUS is left out and asked again. */
static void expect_fatal(const char *list_reply, const char *running_reply,
                         const char *session_reply, const char *status_reply) {
    UiController ui;
    char command[nbt::gui::kCommandMax];
    unsigned timeout;
    CHECK(initUi(&ui, "lo", 0) == 0);
    CHECK(nextRequest(&ui, now, command, sizeof(command), &timeout) == 1);
    if (list_reply || running_reply) {
        if (running_reply) {
            CHECK(replyUi(&ui, "APPS\t2\tdemo\ttest", now) == 0);
            CHECK(nextRequest(&ui, now, command, sizeof(command), &timeout) == 1);
        }
        CHECK(replyUi(&ui, list_reply ? list_reply : running_reply, now) == 1);
        CHECK(ui.screen == nbt::gui::Error && !ui.fatal && view_contains(&ui, "Retry") &&
              view_contains(&ui, "Cannot list applications"));
        press(&ui, nbt::gui::KeySelect, 1);
        exchange(&ui, "LIST", "APPS\t0");
        exchange(&ui, "RUNNING status", "RUNNING\t0");
        CHECK(ui.screen == nbt::gui::Apps);
        return;
    }
    CHECK(replyUi(&ui, "APPS\t2\tdemo\ttest", now) == 0);
    CHECK(nextRequest(&ui, now, command, sizeof(command), &timeout) == 1);
    CHECK(replyUi(&ui, "RUNNING\t0", now) == 0);
    ui.queued = nbt::gui::R_SESSION; /* as open_session */
    CHECK(nextRequest(&ui, now, command, sizeof(command), &timeout) == 1);
    if (session_reply) {
        CHECK(replyUi(&ui, session_reply, now) == -1);
        goto fatal;
    }
    CHECK(replyUi(&ui, "SESSION\t127.0.0.1:1", now) == 0);
    CHECK(nextRequest(&ui, now, command, sizeof(command), &timeout) == 1);
    {
        const nbt::gui::Screen before = ui.screen;
        CHECK(!strcmp(command, "STATUS") && replyUi(&ui, status_reply, now) == 1);
        CHECK(ui.screen == before && before != nbt::gui::Error && !ui.fatal && !ui.outstanding);
    }
    return;
fatal:
    CHECK(ui.screen == nbt::gui::Error && ui.fatal && view_contains(&ui, "protocol"));
    CHECK(!ui.hasWifi());
    CHECK(nextRequest(&ui, now, command, sizeof(command), &timeout) == 0);
    press(&ui, nbt::gui::KeySelect, 1);
    CHECK(wantsExit(&ui));
}

static void test_malformed_replies(void) {
    static const char *lists[] = {"APPS\t2\ttest",
                                  "APPS\t1\ttest\tmore",
                                  "APPS\t2\ttest\ttest",
                                  "APPS\t1\tTest",
                                  "APPS\t1\t../x",
                                  "APPS\t17",
                                  "APPS\t01\ttest",
                                  "APPS\t\ttest",
                                  "APPS",
                                  "APPS\t-1",
                                  "APPS\t1\t",
                                  "OK",
                                  "ERR",
                                  "ERR Bad",
                                  "APPS\t99999999999999999999",
                                  "APPS\t1\ttest\t"};
    // An application the last LIST lacks is no error (test_open_after_install).
    static const char *runnings[] = {"RUNNING\t2\ttest\ttest",
                                     "RUNNING\t1",
                                     "RUNNING\t0\ttest",
                                     "RUNNING",
                                     "RUNNING\t3\tdemo\ttest\tdemo",
                                     "RUNNING\t1\tTest",
                                     "APPS\t0",
                                     "OK",
                                     "RUNNING\t1\ttest\t",
                                     "RUNNING\t1\ttest|",
                                     "RUNNING\t1\ttest|abcdefghijklmnopqrstuvwxy",
                                     "RUNNING\t1\ttest|bad\n",
                                     "RUNNING\t1\ttest|bad\x7f"};
    static const char *sessions[] = {"SESSION\t127.0.0.1",
                                     "SESSION\t127.0.0.1:65536",
                                     "SESSION\t256.0.0.1:1",
                                     "SESSION\t1.2.3:4",
                                     "SESSION\t1.2.3.4.5:4",
                                     "SESSION\t1..3.4:4",
                                     "SESSION\t1.2.3.4:4:5",
                                     "SESSION\t1.2.3.4:4\tlegacy-token",
                                     "SESSION\t1.2.3.4:4\tDIRECT-03-X\tshort",
                                     "OK"};
    static const char *statuses[] = {"STATUS\t8\ttest\tv1\t-\t0\t-\tx",
                                     "STATUS\t6\ttest\tv1\tv2\t2\t" DIGEST_A "\tx",
                                     "STATUS\t2\ttest\tv1\tv2\t2\t-\tx",
                                     "STATUS\t2\ttest\tv1\t-\t2\t" DIGEST_A "\tx",
                                     "STATUS\t1\ttest\tv1\tv2\t0\t-\tx",
                                     "STATUS\t1\ttest\tv1\t-\t3\t-\tx",
                                     "STATUS\t1\ttest\tv1\t-\t0\t" DIGEST_A "\tx",
                                     "STATUS\t2\ttest\tv1\tv2\t2\t" DIGEST_A "0\tx",
                                     "STATUS\t2\ttest\tv1\tv2\t02\t" DIGEST_A "\tx",
                                     "STATUS\t2\t-\tv1\tv2\t2\t" DIGEST_A "\tx",
                                     "STATUS\t1\tte st\tv1\t-\t0\t-\tx",
                                     "STATUS\t1\ttest\tv1\t-\t0\t-",
                                     "STATUS\t1\ttest\tv1\t-\t0\t-\tx\ty\tz",
                                     "STATUS\t1\ttest\tv1\t-\t0\t-\tx\t",
                                     "STATUS\t1\ttest\tv1\t-\t0\t-\tx\t Alice",
                                     "STATUS\t1\ttest\tv1\t-\t0\t-\tx\tA|B",
                                     "STATUS\t1\ttest\tv1\t-\t0\t-\t",
                                     "STATUS\t1\ttest\tv/1\t-\t0\t-\tx",
                                     "STATUS\t11\ttest\tv1\t-\t0\t-\tx",
                                     "STATUS\t2\ttest\tv1\tv2\t18446744073709551616\t" DIGEST_A
                                     "\tx",
                                     "OK"};
    size_t i;
    for (i = 0; i < sizeof(lists) / sizeof(lists[0]); ++i) {
        expect_fatal(lists[i], NULL, NULL, NULL);
    }
    for (i = 0; i < sizeof(runnings) / sizeof(runnings[0]); ++i) {
        expect_fatal(NULL, runnings[i], NULL, NULL);
    }
    for (i = 0; i < sizeof(sessions) / sizeof(sessions[0]); ++i) {
        expect_fatal(NULL, NULL, sessions[i], NULL);
    }
    for (i = 0; i < sizeof(statuses) / sizeof(statuses[0]); ++i) {
        expect_fatal(NULL, NULL, NULL, statuses[i]);
    }
}

/* Settings > Add phone, from the main menu. */
static void add_phone(UiController *ui) {
    manager_settings(ui);
    open_entry(ui, nbt::gui::EntryPair);
    press(ui, nbt::gui::KeySelect, 1);
    CHECK(ui->screen == nbt::gui::PairMethod);
}

/* Add phone > Wi-Fi when the car's Wi-Fi does not come up: "Opening pairing"
 * while the worker tries (up to ten seconds), then why and what to do, under
 * Add phone's title. From 0.29.0 to 0.57.1 the screen was the same before and
 * after: "the Wi-Fi option does nothing". */
static void test_wifi_pairing_failure_is_said(void) {
    const struct {
        const nbt::platform::Unit *unit;
        const char *settings;
        size_t wifiRow;
        const char *reply;
        const char *why;
    } cases[] = {
        {&nbt::platform::kEvo, MANAGER_SETTINGS, 1, "ERR network-unavailable",
         "The car's Wi-Fi did not start. Turn it on in iDrive, or pair with USB"},
        {&nbt::platform::kEvo, MANAGER_SETTINGS, 1, "ERR session",
         "NBT Manager is busy; try again in a moment"},
        {&nbt::platform::kEvo, MANAGER_SETTINGS, 1, "ERR invalid-command", "Cannot open session"},
        /* No USB to send the driver to: Connection Wi-Fi only, a unit without it. */
        {&nbt::platform::kEvo, "SETTINGS\t1\trestart\tconnection|Connection|wifi|auto,wifi,usb,off",
         0, "ERR network-unavailable",
         "The car's Wi-Fi did not start. Turn it on in iDrive's settings"},
        {&nbt::platform::kEntryNav2, MANAGER_SETTINGS, 0, "ERR network-unavailable",
         "The car's Wi-Fi did not start. Turn it on in iDrive's settings"}};
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        nbt::platform::selectUnit(*cases[i].unit);
        UiController ui;
        loaded(&ui, "APPS\t1\ttest", "RUNNING\t0");
        while (ui.focus < ui.appCount) {
            press(&ui, nbt::gui::KeyDown, 1);
        }
        press(&ui, nbt::gui::KeySelect, 1);
        exchange(&ui, "SETTINGS manager live", cases[i].settings);
        open_entry(&ui, nbt::gui::EntryPair);
        press(&ui, nbt::gui::KeySelect, 1);
        CHECK(ui.screen == nbt::gui::PairMethod && !view_contains(&ui, "Opening pairing"));
        ui.focus = cases[i].wifiRow;
        CHECK(!strcmp(view(&ui).items[view(&ui).focus], "Wi-Fi"));
        press(&ui, nbt::gui::KeySelect, 1);
        /* Asked and not answered yet: said, and no second push meanwhile. */
        CHECK(view_contains(&ui, "Opening pairing") && view(&ui).busy);
        Request request;
        CHECK(ui.nextRequest(now, request) == 1 && !strcmp(request.command, "SESSION lo 0"));
        CHECK(ui.screen == nbt::gui::PairMethod && view_contains(&ui, "Opening pairing") &&
              view(&ui).busy);
        press(&ui, nbt::gui::KeySelect, 0);
        CHECK(ui.reply(cases[i].reply, now) == 0);
        UiView v = view(&ui);
        CHECK(ui.screen == nbt::gui::Result && !strcmp(v.title, "Add phone") &&
              !strcmp(v.lines[0], "Cannot pair a phone") && lines_contain(&ui, cases[i].why));
        CHECK(v.itemCount == 1 && !strcmp(v.items[0], "OK") && !v.hint[0] && v.countdown == -1);
        /* It stays until read; OK goes back to Add phone, the other way a turn away. */
        now += nbt::gui::kResultCloseMs;
        idle(&ui);
        CHECK(ui.screen == nbt::gui::Result && lines_contain(&ui, cases[i].why));
        press(&ui, nbt::gui::KeySelect, 1);
        CHECK(ui.screen == nbt::gui::PairMethod && !view_contains(&ui, "Opening pairing") &&
              !view(&ui).busy && !ui.queued);
    }
    nbt::platform::selectUnit(nbt::platform::kEvo);
    /* In every language both lines of the reason hold all of it. */
    const nbt::gui::TextId reasons[] = {nbt::gui::T_PAIR_WIFI_OFF_USB, nbt::gui::T_PAIR_WIFI_OFF};
    for (unsigned language = 0; language < nbt::model::kLanguageCount; ++language) {
        nbt::gui::setCurrentLanguage(static_cast<nbt::model::Language>(language));
        for (size_t r = 0; r < sizeof(reasons) / sizeof(reasons[0]); ++r) {
            UiController ui;
            CHECK(initUi(&ui, "lo", 0) == 0);
            ui.showResult(nbt::gui::text(nbt::gui::T_CANNOT_PAIR), nbt::gui::text(reasons[r]),
                          nbt::gui::R_SESSION);
            const UiView v = view(&ui);
            const size_t shown = strlen(v.lines[1]) + (v.lineCount > 2 ? strlen(v.lines[2]) : 0);
            const size_t whole = strlen(nbt::gui::text(reasons[r]));
            CHECK(v.lineCount >= 2 && v.lineCount <= 3 && (shown == whole || shown + 1 == whole));
        }
    }
    nbt::gui::setCurrentLanguage(nbt::model::LangEn);
}

/* Whatever the worker refuses on Add phone, the screen changes: a refusal
 * that leaves it as it was reads as a row that does nothing. */
static void test_add_phone_refusals_change_the_screen(void) {
    static const char *const errors[] = {
        "ERR network-unavailable", "ERR session",  "ERR connection-usb", "ERR connection-wifi",
        "ERR connection-off",      "ERR usb-busy", "ERR busy",           "ERR invalid-command",
        "ERR something-new"};
    for (size_t row = 0; row < 3; ++row) { /* USB, Wi-Fi, Release USB */
        for (size_t e = 0; e < sizeof(errors) / sizeof(errors[0]); ++e) {
            UiController ui;
            loaded(&ui, "APPS\t1\ttest", "RUNNING\t0");
            add_phone(&ui);
            CHECK(view(&ui).itemCount == 3);
            const UiView before = view(&ui);
            ui.focus = row;
            press(&ui, nbt::gui::KeySelect, 1);
            Request request;
            CHECK(ui.nextRequest(now, request) == 1);
            CHECK(ui.reply(errors[e], now) == 0 && !ui.fatal);
            UiView after = view(&ui);
            after.focus = before.focus; /* the row pushed is no change */
            if (after == before) {
                fprintf(stderr, "Add phone row %zu: '%s' changes nothing\n", row, errors[e]);
            }
            CHECK(!(after == before));
        }
    }
}

/* An error shown after an install in the same run stays until read. The
 * worker says Installed until the next session, and from 0.44.0 to 0.57.1 any
 * later result took that for its own: the hint, the bar, closed after 8 s. */
static void test_error_result_after_an_install_stays(void) {
    UiController ui;
    loaded(&ui, "APPS\t1\ttest", "RUNNING\t0");
    open_session(&ui, "SESSION lo 0", "SESSION\t127.0.0.1:4567");
    poll_status(&ui,
                "STATUS\t2\ttest\tv1\tv2\t2\t" DIGEST_A "\tPackage verified; approve in iDrive");
    press(&ui, nbt::gui::KeyUp, 1);
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "APPROVE " DIGEST_A " normal", "OK installing");
    poll_status(&ui, "STATUS\t4\ttest\tv2\t-\t0\t-\tUpdate installed");
    UiView v = view(&ui);
    /* The install's own result: it closes by itself and offers Open. */
    CHECK(ui.screen == nbt::gui::Result && v.countdown == 100 && v.itemCount == 2 &&
          v.installCard && !strcmp(v.hint, "Closes automatically \xC2\xB7 Turn to keep open"));
    press(&ui, nbt::gui::KeySelect, 1);
    menuStatus = "STATUS\t4\ttest\tv2\t-\t0\t-\tUpdate installed"; /* nothing cancelled it */
    exchange(&ui, "LIST", "APPS\t1\ttest");
    exchange(&ui, "RUNNING status", "RUNNING\t0");
    menuStatus = "STATUS\t0\t-\t-\t-\t0\t-\tIdle";
    CHECK(ui.screen == nbt::gui::Apps && ui.status.state == nbt::gui::W_INSTALLED);
    /* Later: Add phone > USB, which the worker refuses. */
    add_phone(&ui);
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "PHONE OPEN USB", "ERR usb-busy");
    v = view(&ui);
    CHECK(ui.screen == nbt::gui::Result && view_contains(&ui, "USB in use or unavailable"));
    CHECK(v.countdown == -1 && !v.hint[0] && v.itemCount == 1 && !strcmp(v.items[0], "OK") &&
          !v.installCard && !ui.resultCanLaunch());
    now += nbt::gui::kResultCloseMs;
    exchange(&ui, "STATUS", "STATUS\t4\ttest\tv2\t-\t0\t-\tUpdate installed");
    v = view(&ui);
    CHECK(ui.screen == nbt::gui::Result && view_contains(&ui, "USB in use or unavailable") &&
          v.countdown == -1 && !v.hint[0] && v.itemCount == 1);
}

/* A stop after a phone's package was rejected: the worker still says Failed
 * (nothing cancels a rejected upload), which is no word on the stop. "Cannot
 * stop <app>" showed although it stopped. */
static void test_stop_after_a_rejected_package(void) {
    UiController ui;
    loaded(&ui, "APPS\t1\ttest", "RUNNING\t1\ttest");
    menuStatus = "STATUS\t7\t-\t-\t-\t0\t-\tReceiving the package";
    now += nbt::gui::kPollMs;
    exchange(&ui, "RUNNING status", "RUNNING\t1\ttest");
    menuStatus = "STATUS\t0\t-\t-\t-\t0\t-\tIdle";
    CHECK(ui.screen == nbt::gui::Progress && ui.receiving);
    poll_status(&ui, "STATUS\t5\t-\t-\t-\t0\t-\tPackage rejected: not an NBT Manager package");
    CHECK(ui.screen == nbt::gui::Result && view_contains(&ui, "Upload rejected") && !ui.queued);
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "LIST", "APPS\t1\ttest");
    exchange(&ui, "RUNNING status", "RUNNING\t1\ttest");
    press(&ui, nbt::gui::KeyUp, 1); /* from Settings back onto the application */
    options(&ui, "SETTINGS test live", "SETTINGS\t0\trestart");
    CHECK(!strcmp(view(&ui).items[1], "Stop test"));
    press(&ui, nbt::gui::KeyDown, 1);
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "STOP test", "OK");
    exchange(&ui, "STATUS", "STATUS\t5\t-\t-\t-\t0\t-\tStopping application");
    CHECK(ui.stopping && view_contains(&ui, "Stopping test") && !view_contains(&ui, "Cannot stop"));
    poll_status(&ui, "STATUS\t5\t-\t-\t-\t0\t-\tApplication stopped");
    CHECK(!ui.stopping && !view_contains(&ui, "Cannot stop") &&
          !strcmp(view(&ui).toast, "test stopped"));
    exchange(&ui, "RUNNING status", "RUNNING\t0");
    CHECK(ui.screen == nbt::gui::Settings && !view_contains(&ui, "Stop test"));
}

/* A car whose Wi-Fi name is not plain ASCII ("BMW Müller"): its code, not
 * "Worker protocol error". Control bytes and broken UTF-8 stay refused. */
static void test_wifi_name_beyond_ascii(void) {
    enum { W = 640, H = 240 };
    static unsigned char memory[W * H * 4];
    Frame frame = {memory, sizeof(memory), W, H, W * 4};
    UiController ui;
    UiView v;
    QrCode qr;
    char text[256];
    loaded(&ui, "APPS\t1\ttest", "RUNNING\t0");
    pair_from_settings(&ui, "SESSION\t172.16.222.1:8080\tDIRECT-03-BMW M\xC3\xBC"
                            "ller\tpassphrase");
    CHECK(!ui.fatal && ui.hasWifi());
    exchange(&ui, "PHONE OPEN", "OK");
    CHECK(ui.screen == nbt::gui::Pairing && view_contains(&ui, "Scan this Wi-Fi code"));
    CHECK(pairingLink(&ui, text, sizeof(text)) == 0 &&
          !strcmp(text, "WIFI:T:WPA;S:DIRECT-03-BMW M\xC3\xBC"
                        "ller;P:passphrase;;"));
    /* The name is in the code alone, never drawn: the screen with its code. */
    CHECK(encodeQr(qr, reinterpret_cast<const unsigned char *>(text), strlen(text), -1) == 0);
    CHECK(viewGet(&ui, &v) == 0 && renderUi(&v, &qr, &frame) == 0);
    CHECK(nbt::gui::wifiSsidValid("BMW \xE8\xBB\x8A") &&
          nbt::gui::wifiSsidValid("BMW \xF0\x9F\x9A\x97") &&
          nbt::gui::wifiSsidValid(
              "\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9"
              "\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9"));
    static const char *const bad[] = {"",
                                      "BMW\x01",
                                      "BMW\x7f",
                                      "BMW\xC2\x85", /* a C1 control */
                                      "BMW M\xFC"
                                      "ller",     /* Latin-1, not UTF-8 */
                                      "BMW\xC3",  /* cut short */
                                      "BMW\x80",  /* a stray continuation */
                                      "\xC0\xAF", /* longer forms of '/' */
                                      "\xE0\x80\xAF",
                                      "\xF0\x80\x80\xAF",
                                      "\xED\xA0\x80",     /* a surrogate */
                                      "\xF4\x90\x80\x80", /* beyond U+10FFFF */
                                      "\xF8\x88\x80\x80\x80",
                                      "0123456789abcdef0123456789abcde\xC3\xA9"}; /* 33 bytes */
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        CHECK(!nbt::gui::wifiSsidValid(bad[i]));
    }
    CHECK(!nbt::gui::wifiSsidValid(NULL));
    expect_fatal(NULL, NULL,
                 "SESSION\t1.2.3.4:4\tDIRECT-03-BMW M\xFC"
                 "ller\tpassphrase",
                 NULL);
}

static void test_errors_and_misuse(void) {
    UiController ui;
    WorkerStatus status;
    char command[nbt::gui::kCommandMax], long_reply[1100];
    unsigned timeout;
    CHECK(initUi(NULL, "lo", 0) == -1);
    CHECK(initUi(&ui, "bad if", 0) == -1);
    CHECK(initUi(&ui, "averyveryverylongif", 0) == -1);
    CHECK(initUi(&ui, "lo", 65536) == -1);
    CHECK(initUi(&ui, "lo", 0) == 0);
    /* A host notice is a dialog on the main menu until closed. */
    setNotice(&ui, "Controller config invalid; defaults used");
    exchange(&ui, "LIST", "APPS\t1\ttest");
    exchange(&ui, "RUNNING status", "RUNNING\t0");
    CHECK(view_contains(&ui, "Controller config invalid") && view(&ui).modal.shown &&
          view(&ui).lineCount == 1);
    press(&ui, nbt::gui::KeySelect, 1); /* OK */
    CHECK(!view(&ui).modal.shown && !ui.notice[0]);
    press(&ui, nbt::gui::KeyDown, 1);
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "SETTINGS manager live", MANAGER_SETTINGS);
    CHECK(ui.screen == nbt::gui::SettingsSections && !view_contains(&ui, "Controller config"));
    press(&ui, nbt::gui::KeyBack, 1);
    exchange(&ui, "RUNNING status", "RUNNING\t0");
    CHECK(ui.screen == nbt::gui::Apps && !view_contains(&ui, "Controller config"));
    CHECK(initUi(&ui, "lo", 0) == 0);
    CHECK(replyUi(&ui, "APPS\t0", now) == -1); /* nothing outstanding */
    CHECK(nextRequest(&ui, now, command, 4, &timeout) == -1);
    exchange(&ui, "LIST", "ERR list");
    CHECK(ui.screen == nbt::gui::Error && !ui.fatal && view_contains(&ui, "Retry") &&
          !strcmp(view(&ui).title, "Error"));
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "LIST", "APPS\t0");
    exchange(&ui, "RUNNING status", "ERR list");
    CHECK(ui.screen == nbt::gui::Error);
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "LIST", "APPS\t0");
    exchange(&ui, "RUNNING status", "RUNNING\t0");
    CHECK(view_contains(&ui, "No applications") && view(&ui).itemCount == 1);
    CHECK(initUi(&ui, "lo", 0) == 0);
    CHECK(nextRequest(&ui, now, command, sizeof(command), &timeout) == 1);
    requestFailed(&ui);
    CHECK(ui.screen == nbt::gui::Error && ui.fatal && view_contains(&ui, "unavailable"));
    CHECK(nextRequest(&ui, now, command, sizeof(command), &timeout) == 0);
    press(&ui, nbt::gui::KeyBack, 1);
    CHECK(wantsExit(&ui) && wantsExit(NULL));
    memset(long_reply, 'a', sizeof(long_reply) - 1);
    long_reply[sizeof(long_reply) - 1] = 0;
    memcpy(long_reply, "STATUS\t1\t", 9);
    CHECK(UiController::parseStatus(long_reply, status) == -1);
    CHECK(UiController::parseStatus("STATUS\t0\t-\t-\t-\t0\t-\t-", status) == 0 &&
          !status.message[0] && !status.app[0]);
    // The developer key's name, when a developer key signed the package.
    CHECK(UiController::parseStatus("STATUS\t2\ttest\tv1\tv2\t2\t" DIGEST_A
                                    "\tPackage verified; approve in iDrive\tAlice Dev",
                                    status) == 0 &&
          !strcmp(status.developer, "Alice Dev"));
    CHECK(UiController::parseStatus("STATUS\t0\t-\t-\t-\t0\t-\tIdle\t-", status) == 0 &&
          !status.developer[0] && !status.permissions);
    // Its permissions, and those an update adds (docs/permissions.md).
    CHECK(UiController::parseStatus("STATUS\t2\ttest\tv1\tv2\t2\t" DIGEST_A
                                    "\tPackage verified; approve in iDrive\t-\tperm:304:200",
                                    status) == 0 &&
          status.permissions == 0x304 && status.newPermissions == 0x200 && !status.developer[0]);
    const char *badPermissions[] = {"clear-codes", "perm:304:800", "perm:3fff:0",
                                    "perm:4:4x",   "perm:4",       "perm::"};
    for (const char *bad : badPermissions) {
        char reply[256];
        snprintf(reply, sizeof(reply),
                 "STATUS\t2\ttest\tv1\tv2\t2\t" DIGEST_A
                 "\tPackage verified; approve in iDrive\tAlice\t%s",
                 bad);
        CHECK(UiController::parseStatus(reply, status) == -1);
    }
    CHECK(-1 == -1);
}

static void test_app_settings(void) {
    UiController ui;
    UiView v;
    loaded(&ui, "APPS\t2\tdemo\ttest", "RUNNING\t0");
    press(&ui, nbt::gui::KeyDown, 1);
    options(&ui, "SETTINGS test live",
            "SETTINGS\t2\trestart\tbackground|Background color|blue|blue,red,green,black"
            "\tsize|Text size|small|small,large");
    v = view(&ui);
    CHECK(ui.screen == nbt::gui::Settings && !strcmp(v.title, "test settings") && v.itemCount == 4);
    CHECK(!strcmp(v.items[0], "Background color") && !strcmp(v.itemValue[0], "blue") &&
          !strcmp(v.items[1], "Text size") && !strcmp(v.itemValue[1], "small") &&
          !strcmp(v.items[2], "Start with the car") && !strcmp(v.itemValue[2], "off") &&
          !strcmp(v.items[3], "Uninstall test"));
    press(&ui, nbt::gui::KeySelect, 1);
    v = view(&ui);
    CHECK(ui.screen == nbt::gui::Choice && !strcmp(v.title, "Background color") &&
          v.itemCount == 4 && v.focus == 0);
    CHECK(!strcmp(v.items[0], "blue") && !strcmp(v.itemValue[0], "current") &&
          !strcmp(v.items[1], "red") && view_contains(&ui, "test settings"));
    /* BACK leaves the choice unchanged. */
    press(&ui, nbt::gui::KeyDown, 1);
    press(&ui, nbt::gui::KeyBack, 1);
    CHECK(ui.screen == nbt::gui::Settings && ui.focus == 0 && !ui.queued);
    press(&ui, nbt::gui::KeySelect, 1);
    press(&ui, nbt::gui::KeyDown, 1);
    press(&ui, nbt::gui::KeySelect, 1);
    press(&ui, nbt::gui::KeySelect, 0); /* busy while saving */
    exchange(&ui, "SET test background red", "OK");
    CHECK(ui.screen == nbt::gui::Settings && ui.focus == 0);
    exchange(&ui, "SETTINGS test live",
             "SETTINGS\t2\trestart\tbackground|Background color|red|blue,red,green,black"
             "\tsize|Text size|small|small,large");
    CHECK(!strcmp(view(&ui).items[0], "Background color") &&
          !strcmp(view(&ui).itemValue[0], "red"));
    /* The second setting opens on its current value; a refused save says so. */
    press(&ui, nbt::gui::KeyDown, 1);
    press(&ui, nbt::gui::KeySelect, 1);
    CHECK(ui.screen == nbt::gui::Choice && ui.focus == 0 && !strcmp(view(&ui).title, "Text size"));
    press(&ui, nbt::gui::KeyDown, 1);
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "SET test size large", "ERR settings");
    CHECK(ui.screen == nbt::gui::Settings && ui.focus == 1 &&
          !strcmp(view(&ui).toast, "Cannot save the setting"));
    /* Settings that can no longer be read return to the main menu. */
    exchange(&ui, "SETTINGS test live", "ERR settings");
    CHECK(ui.screen == nbt::gui::Apps && ui.focus == 1 &&
          view_contains(&ui, "Cannot read test settings"));
    exchange(&ui, "RUNNING status", "RUNNING\t0");
    press(&ui, nbt::gui::KeySelect, 1); /* OK closes its dialog */
    /* The manager's own settings, through the worker's reserved name. */
    press(&ui, nbt::gui::KeyDown, 1);
    press(&ui, nbt::gui::KeySelect, 1);
    CHECK(!view_contains(&ui, "Cannot read"));
    exchange(&ui, "SETTINGS manager live", MANAGER_SETTINGS);
    v = view(&ui);
    CHECK(ui.screen == nbt::gui::SettingsSections && !strcmp(v.title, "Settings") &&
          v.itemCount == 6);
    ui.focus = nbt::gui::SectionController;
    press(&ui, nbt::gui::KeySelect, 1);
    v = view(&ui);
    CHECK(!strcmp(v.title, "Controller") && !strcmp(v.items[1], "Hand back controller") &&
          !strcmp(v.itemValue[1], "off") &&
          view_contains(&ui, "Changes apply when the manager next opens"));
    press(&ui, nbt::gui::KeyBack, 1);
    ui.focus = nbt::gui::SectionMaintenance;
    press(&ui, nbt::gui::KeySelect, 1);
    CHECK(!strcmp(view(&ui).items[0], "Debug log") && !strcmp(view(&ui).itemValue[0], "off"));
    press(&ui, nbt::gui::KeySelect, 1);
    CHECK(ui.screen == nbt::gui::Choice && !strcmp(view(&ui).title, "Debug log") &&
          !strcmp(view(&ui).lines[0], "Settings"));
    press(&ui, nbt::gui::KeyDown, 1);
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "SET manager debug_log on", "OK");
    exchange(&ui, "SETTINGS manager live",
             "SETTINGS\t4\trestart\tdebug_log|Debug log|on|off,on\tinvert|Invert knob|off|off,on"
             "\trelease|Hand back controller|off|off,on"
             "\tnative_audio|Native audio|media|interrupt,media");
    CHECK(ui.screen == nbt::gui::Settings && !strcmp(view(&ui).items[0], "Debug log") &&
          !strcmp(view(&ui).itemValue[0], "on"));
    press(&ui, nbt::gui::KeyBack, 1);
    ui.focus = nbt::gui::SectionSound;
    press(&ui, nbt::gui::KeySelect, 1);
    CHECK(!strcmp(view(&ui).items[0], "Native audio") &&
          !strcmp(view(&ui).itemValue[0], "Media source"));
    /* BACK returns to the sections, then to the main menu, on Settings. */
    press(&ui, nbt::gui::KeyBack, 1);
    press(&ui, nbt::gui::KeyBack, 1);
    CHECK(ui.screen == nbt::gui::Apps && ui.focus == 2);
    exchange(&ui, "RUNNING status", "RUNNING\t0");
    /* Without applications, Settings still has the manager's. */
    loaded(&ui, "APPS\t0", "RUNNING\t0");
    press(&ui, nbt::gui::KeySelect, 1); /* Settings comes first */
    exchange(&ui, "SETTINGS manager live", MANAGER_SETTINGS);
    CHECK(ui.screen == nbt::gui::SettingsSections && view(&ui).itemCount == 6);
    /* Full declarations exceed the old 1024-byte limit; all twelve settings
     * remain navigable, followed by Stop and Uninstall for a running app. */
    {
        char reply[nbt::gui::kReplyMax];
        size_t i, used = (size_t)snprintf(reply, sizeof(reply), "SETTINGS\t12\tlive");
        for (i = 0; i < 12; ++i) {
            int n = snprintf(reply + used, sizeof(reply) - used,
                             "\tkey%013u|Label with twenty "
                             "chars|abcdefghijkl|abcdefghijkl,bcdefghijklm,cdefghijklmn,"
                             "defghijklmno,efghijklmnop,fghijklmnopq",
                             (unsigned)i);
            CHECK(n > 0 && (size_t)n < sizeof(reply) - used);
            used += (size_t)n;
        }
        CHECK(used > 1024);
        loaded(&ui, "APPS\t1\ttest", "RUNNING\t1\ttest");
        options(&ui, "SETTINGS test live", reply);
        CHECK(ui.settings.count == 12 && view(&ui).itemCount == 15);
        CHECK(view_contains(&ui, "Changes apply at once"));
        for (i = 0; i < 11; ++i) {
            press(&ui, nbt::gui::KeyDown, 1);
        }
        press(&ui, nbt::gui::KeySelect, 1);
        CHECK(ui.screen == nbt::gui::Choice && view(&ui).itemCount == 6);
        press(&ui, nbt::gui::KeyDown, 1);
        press(&ui, nbt::gui::KeySelect, 1);
        exchange(&ui, "SET test key0000000000011 bcdefghijklm", "OK");
        exchange(&ui, "SETTINGS test live", reply);
        CHECK(ui.screen == nbt::gui::Settings && ui.focus == 11);
    }
    /* Malformed replies are protocol errors. */
    {
        static const char *const bad[] = {
            "SETTINGS\t1\trestart",
            "SETTINGS\t13\trestart",
            "SETTINGS\t0\tunknown",
            "SETTINGS\t-1\tlive",
            "SETTINGS\t99999999\tlive",
            "SETTINGS\t1\trestart\tbackground|Background|pink|blue,red",
            "SETTINGS\t2\trestart\tx|A|a|a\tx|B|b|b",
            "SETTINGS\t1\trestart\tBad|A|a|a",
            "SETTINGS\t1\trestart\tx|A|a|a|b",
            "SETTINGS\t1\trestart\tx||a|a",
            "SETTINGS\t1\trestart\tx|A|a|a,a",
            "SETTINGS\t1\trestart\tx|A|a|a,b,c,d,e,f,g",
            "SETTINGS\t1\trestart\tx|A|a|",
            "SETTINGS\t1\trestart\tx|A|a|toolongchoice1",
            "SETTINGS\t01\trestart\tx|A|a|a",
            "SETTINGS\t0\trestart+bogus",
            "SETTINGS\t0\t+autostart",
            "SETTINGS\t0\tautostart+live",
            "OK"};
        size_t i;
        for (i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
            loaded(&ui, "APPS\t1\ttest", "RUNNING\t0");
            press(&ui, nbt::gui::KeyOption, 1);
            {
                char command[nbt::gui::kCommandMax];
                unsigned timeout;
                CHECK(nextRequest(&ui, now, command, sizeof(command), &timeout) == 1 &&
                      !strcmp(command, "SETTINGS test live"));
                if (replyUi(&ui, bad[i], now) != -1) {
                    fprintf(stderr, "accepted: %s\n", bad[i]);
                }
            }
            CHECK(ui.screen == nbt::gui::Error && ui.fatal);
        }
    }
}

static uint32_t pixel(const Frame *f, size_t x, size_t y) {
    uint32_t value;
    memcpy(&value, f->pixels + y * f->stride + x * 4, sizeof(value));
    return value;
}

/* The scroll bar column of a frame (16 px margin, 6 px bar), below the
 * header: the topmost and bottom-most rows of the thumb, and whether its
 * track is there at all. */
static int scrollbar(const Frame *f, size_t *top, size_t *bottom) {
    size_t x = f->width - 16 - 3, y;
    int track = 0;
    *top = *bottom = 0;
    for (y = 48; y < f->height; ++y) {
        uint32_t c = pixel(f, x, y) & 0xffffffu;
        if (c == nbt::gui::palette(0).track) {
            track = 1;
        }
        if (c == nbt::gui::palette(0).muted) {
            if (!*bottom) {
                *top = y;
            }
            *bottom = y + 1;
            track = 1;
        }
    }
    return track;
}

static void test_rendering(void) {
    enum { W = 640, H = 240, GUARD = 64 };
    static unsigned char memory[GUARD + W * H * 4 + GUARD];
    Frame frame;
    UiController ui;
    UiView v;
    size_t i;
    char c[2] = {0, 0};
    memset(memory, 0xa5, sizeof(memory));
    frame.pixels = memory + GUARD;
    frame.bytes = W * H * 4;
    frame.width = W;
    frame.height = H;
    frame.stride = W * 4;
    for (i = 1; i < 256; ++i) {
        c[0] = (char)i;
        CHECK(frame.text(c, 0, 0, 1, 0xffffffffu).ok());
    }
    verified_review(&ui, DIGEST_A);
    CHECK(viewGet(&ui, &v) == 0 && renderUi(&v, NULL, &frame) == 0);
    CHECK(initUi(&ui, "lo", 0) == 0);
    exchange(&ui, "LIST",
             "APPS\t16\ta0\ta1\ta2\ta3\ta4\ta5\ta6\ta7\ta8\ta9\tb0\tb1\tb2\tb3\tb4"
             "\tb5555555555555555555555555555555555555555555555");
    exchange(&ui, "RUNNING status",
             "RUNNING\t16\ta0\ta1\ta2\ta3\ta4\ta5\ta6\ta7\ta8\ta9\tb0\tb1\tb2\tb3\tb4"
             "\tb5555555555555555555555555555555555555555555555");
    {
        /* 17 items do not fit in 240 px: a scroll bar, whose thumb follows the
         * focus; going back up one item from the end does not move the list. */
        size_t top, bottom, top0, bottom0;
        CHECK(viewGet(&ui, &v) == 0 && renderUi(&v, NULL, &frame) == 0);
        CHECK(scrollbar(&frame, &top0, &bottom0) && bottom0 > top0);
        for (i = 0; i < 20; ++i) {
            pressUi(&ui, nbt::gui::KeyDown);
        }
        CHECK(ui.focus == 16);
        CHECK(viewGet(&ui, &v) == 0 && v.itemCount == 17 && renderUi(&v, NULL, &frame) == 0);
        CHECK(scrollbar(&frame, &top, &bottom) && top > top0 && bottom > bottom0);
        pressUi(&ui, nbt::gui::KeyUp);
        CHECK(viewGet(&ui, &v) == 0 && renderUi(&v, NULL, &frame) == 0);
        CHECK(scrollbar(&frame, &top0, &bottom0) && top0 == top && bottom0 == bottom);
        for (i = 0; i < 20; ++i) {
            pressUi(&ui, nbt::gui::KeyUp);
        }
        CHECK(viewGet(&ui, &v) == 0 && renderUi(&v, NULL, &frame) == 0);
        CHECK(scrollbar(&frame, &top, &bottom) && top < top0);
        pressUi(&ui, nbt::gui::KeyDown);
        CHECK(viewGet(&ui, &v) == 0 && renderUi(&v, NULL, &frame) == 0);
        CHECK(scrollbar(&frame, &top0, &bottom0) && top0 == top);
        /* A list that fits has none. */
        v.itemCount = 3;
        v.focus = 2;
        CHECK(renderUi(&v, NULL, &frame) == 0 && !scrollbar(&frame, &top, &bottom));
        v.itemCount = 17;
        v.focus = 16;
    }
    v.focus = 17;
    CHECK(renderUi(&v, NULL, &frame) == -1);
    /* The pairing code: drawn large on its panel. */
    v.focus = 0;
    strcpy(v.code, "123 456");
    CHECK(renderUi(&v, NULL, &frame) == 0);
    v.code[0] = 0;
    /* The hold progress bar. */
    v.focus = 0;
    v.progress = 0;
    CHECK(renderUi(&v, NULL, &frame) == 0);
    v.progress = 100;
    CHECK(renderUi(&v, NULL, &frame) == 0);
    v.progress = 101;
    CHECK(renderUi(&v, NULL, &frame) == -1);
    v.progress = -2;
    CHECK(renderUi(&v, NULL, &frame) == -1);
    v.progress = -1;
    /* A dialog over the list: a bar, or two choices. */
    v.modal.shown = 1;
    strcpy(v.modal.title, "Stop a0?");
    strcpy(v.modal.text, "Keep holding to stop it");
    v.modal.progress = 30;
    CHECK(renderUi(&v, NULL, &frame) == 0);
    v.modal.progress = -1;
    v.modal.itemCount = 2;
    strcpy(v.modal.items[0], "No");
    strcpy(v.modal.items[1], "Yes, stop");
    v.modal.focus = 1;
    CHECK(renderUi(&v, NULL, &frame) == 0);
    v.modal.focus = 2;
    CHECK(renderUi(&v, NULL, &frame) == -1);
    v.modal.focus = 0;
    v.modal.itemCount = 3;
    CHECK(renderUi(&v, NULL, &frame) == -1);
    v.modal.itemCount = 2;
    v.modal.progress = 101;
    CHECK(renderUi(&v, NULL, &frame) == -1);
    v.modal = Modal();
    v = UiView();
    memset(v.title, 'W', nbt::gui::kTextMax);
    for (i = 0; i < nbt::gui::kLines; ++i) {
        memset(v.lines[i], 'M', nbt::gui::kTextMax);
    }
    v.lineCount = nbt::gui::kLines;
    v.itemCount = nbt::gui::kItems;
    v.focus = nbt::gui::kItems - 1;
    v.busy = 1;
    v.progress = 40;
    for (i = 0; i < nbt::gui::kItems; ++i) {
        memset(v.items[i], 'X', nbt::gui::kTextMax);
    }
    CHECK(renderUi(&v, NULL, &frame) == 0);
    /* The largest dialog, also on the small frames below. */
    v.modal.shown = 1;
    memset(v.modal.title, 'W', nbt::gui::kTextMax);
    memset(v.modal.text, 'M', nbt::gui::kTextMax);
    v.modal.progress = 100;
    v.modal.itemCount = nbt::gui::kModalItems;
    v.modal.focus = nbt::gui::kModalItems - 1;
    for (i = 0; i < nbt::gui::kModalItems; ++i) {
        memset(v.modal.items[i], 'X', nbt::gui::kTextMax);
    }
    CHECK(renderUi(&v, NULL, &frame) == 0);
    frame.width = 40;
    frame.height = 30;
    frame.stride = 40 * 4;
    CHECK(renderUi(&v, NULL, &frame) == 0);
    frame.width = 1;
    frame.height = 1;
    frame.stride = 4;
    CHECK(renderUi(&v, NULL, &frame) == 0);
    frame.bytes = 3;
    CHECK(renderUi(&v, NULL, &frame) == -1);
    for (i = 0; i < GUARD; ++i) {
        CHECK(memory[i] == 0xa5 && memory[sizeof(memory) - 1 - i] == 0xa5);
    }
}

static void test_pairing_qr(void) {
    enum { W = 640, H = 240 };
    static unsigned char memory[W * H * 4];
    Frame frame = {memory, sizeof(memory), W, H, W * 4};
    UiController ui;
    UiView v;
    QrCode qr, empty;
    char link[160];
    size_t side, scale, qx, qy;
    CHECK(initUi(&ui, "uap0", 8080) == 0);
    exchange(&ui, "LIST", "APPS\t1\ttest");
    exchange(&ui, "RUNNING status", "RUNNING\t0");
    open_session(&ui, "SESSION uap0 8080",
                 "SESSION\t172.16.224.1:8080\tDIRECT-03-BMW34567\tpassphrase");
    press(&ui, nbt::gui::KeySelect, 1);
    if (ui.screen == nbt::gui::PairMethod) {
        ui.focus = 1;
        press(&ui, nbt::gui::KeySelect, 1);
    }
    exchange(&ui, "PHONE OPEN", "OK");
    CHECK(pairingLink(&ui, link, sizeof(link)) == 0);
    CHECK(encodeQr(qr, (const unsigned char *)link, strlen(link), -1) == 0 && qr.version_ >= 1);
    CHECK(viewGet(&ui, &v) == 0 && renderUi(&v, &qr, &frame) == 0);
    side = qr.size() + 2 * nbt::ui::kQrQuiet;
    const size_t pad = 6, edge = static_cast<size_t>(nbt::ui::draw::kMargin) / 2;
    const size_t headerBottom =
        12 +
        static_cast<size_t>(lv_font_get_line_height(nbt::ui::fonts(nbt::ui::kEnglish, 1).title));
    const size_t topEdge = headerBottom + edge;
    const size_t roomH = H - topEdge - edge;
    const size_t fits = (roomH - 2 * pad) / side;
    const size_t maxScale = (W / 2 - 2 * pad) / side;
    scale = fits < maxScale ? fits : maxScale; /* strictly below the header */
    qx = W - side * scale - edge - pad;
    qy = topEdge + (roomH - side * scale) / 2;
    CHECK(scale >= 4 && qy > headerBottom);
    CHECK(pixel(&frame, qx, qy) == 0xffffffffu); /* quiet zone */
    CHECK(pixel(&frame, qx + nbt::ui::kQrQuiet * scale, qy + nbt::ui::kQrQuiet * scale) ==
          0xff000000u);
    CHECK(pixel(&frame, qx + (nbt::ui::kQrQuiet + 1) * scale,
                qy + (nbt::ui::kQrQuiet + 1) * scale) == 0xffffffffu);
    CHECK(pixel(&frame, qx - 1, qy) != 0xffffffffu); /* its frame */
    CHECK(pixel(&frame, qx - 1, qy) !=
          pixel(&frame, qx - 8, qy + side * scale / 2)); /* text area */
    /* Too small for a scannable code: the view is drawn without it. */
    frame.width = 100;
    frame.height = 60;
    frame.stride = 100 * 4;
    CHECK(renderUi(&v, &qr, &frame) == 0 && pixel(&frame, 99, 30) != 0xffffffffu);
    empty.clear();
    CHECK(renderUi(&v, &empty, &frame) == -1);
    nbt::ui::Frame pixels = frame.kit();
    CHECK(!qr.render(pixels, 0, 0, 2));
    qr.clear();
    CHECK(qr.empty());
}

static void test_application_status(void) {
    UiController ui;
    char command[nbt::gui::kCommandMax], reply[nbt::gui::kReplyMax], apps[nbt::gui::kReplyMax];
    unsigned timeout;
    size_t i, used, app_used;
    loaded(&ui, "APPS\t2\tdemo\ttest", "RUNNING\t2\tdemo\ttest|Connecting");
    CHECK(!strcmp(view(&ui).items[0], "demo  (running)"));
    CHECK(!strcmp(view(&ui).items[1], "test  (Connecting)"));
    idle(&ui);
    now += nbt::gui::kPollMs;
    exchange(&ui, "RUNNING status", "RUNNING\t1\ttest|Connected | ready");
    CHECK(!strcmp(view(&ui).items[0], "demo"));
    CHECK(!strcmp(view(&ui).items[1], "test  (Connected | ready)"));
    now += nbt::gui::kPollMs;
    CHECK(nextRequest(&ui, now, command, sizeof(command), &timeout) == 1);
    CHECK(!strcmp(command, "RUNNING status") && !view(&ui).busy);
    /* A push/release during the refresh queues the start, without loss. */
    press(&ui, nbt::gui::KeySelect, 1);
    CHECK(releaseUi(&ui, nbt::gui::KeySelect) == 1);
    CHECK(replyUi(&ui, "RUNNING\t1\ttest", now) == 0);
    CHECK(!strcmp(view(&ui).items[1], "test  (running)"));
    exchange(&ui, "START demo", "ERR start");
    exchange(&ui, "RUNNING status", "RUNNING\t0");
    CHECK(!strcmp(view(&ui).items[1], "test"));
    /* Full-size valid reply exceeds the former 1024-byte GUI reply buffer. */
    used = (size_t)snprintf(reply, sizeof(reply), "RUNNING\t16");
    app_used = (size_t)snprintf(apps, sizeof(apps), "APPS\t16");
    for (i = 0; i < 16; ++i) {
        char name[nbt::gui::kIdMax + 1];
        memset(name, 'a', nbt::gui::kIdMax);
        name[nbt::gui::kIdMax] = 0;
        name[0] = (char)('a' + i);
        app_used += (size_t)snprintf(apps + app_used, sizeof(apps) - app_used, "\t%s", name);
        used += (size_t)snprintf(reply + used, sizeof(reply) - used,
                                 "\t%s|abcdefghijklmnopqrstuvwx", name);
    }
    CHECK(used > 1024 && used < sizeof(reply));
    loaded(&ui, apps, reply);
    // The longest name with the longest status fits whole.
    CHECK(strlen(view(&ui).items[0]) == nbt::gui::kIdMax + nbt::gui::kAppStatusMax + 4);
    CHECK(strstr(view(&ui).items[15], "abcdefghijklmnopqrstuvwx)"));
}

static void test_quarantine_unblock_and_abort_app(void) {
    UiController ui;
    loaded(&ui, "APPS\t1\ttest", "RUNNING\t0");
    press(&ui, nbt::gui::KeySelect, 1);
    CHECK(releaseUi(&ui, nbt::gui::KeySelect) == 1);
    exchange(&ui, "START test", "ERR quarantined");
    CHECK(view_contains(&ui, "test blocked after faults"));
    exchange(&ui, "RUNNING status", "RUNNING\t0");
    press(&ui, nbt::gui::KeySelect, 1); /* OK closes its dialog */

    /* OPTION opens Settings with Unblock test before Uninstall test (after Start with the car). */
    options(&ui, "SETTINGS test live", "SETTINGS\t0\tlive");
    CHECK(ui.screen == nbt::gui::Settings && view(&ui).itemCount == 3);
    CHECK(!strcmp(view(&ui).items[1], "Unblock test") &&
          !strcmp(view(&ui).items[2], "Uninstall test"));
    press(&ui, nbt::gui::KeyDown, 1);
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "UNBLOCK test", "OK");
    CHECK(ui.screen == nbt::gui::Settings && view(&ui).itemCount == 2);
    CHECK(!strcmp(view(&ui).toast, "test unblocked"));

    /* abortApp stops a hung/failed screen app with STOP <app> fault and clears stopping on Apps. */
    ui.go(nbt::gui::Apps);
    strcpy(ui.target, "test");
    ui.abortApp(nbt::gui::T_STOPPING_APP);
    CHECK(!strcmp(view(&ui).items[0], "test  (stopping)") && !view(&ui).modal.shown);
    exchange(&ui, "STOP test fault", "OK");
    CHECK(ui.stopping == 1 && ui.screen == nbt::gui::Apps);
    exchange(&ui, "STATUS", "STATUS\t0\t-\t-\t-\t0\t-\tApplication stopped");
    CHECK(ui.stopping == 0 && !view_contains(&ui, "test stopped") && !view(&ui).modal.shown);
    exchange(&ui, "RUNNING status", "RUNNING\t0");
    CHECK(!strcmp(view(&ui).items[0], "test"));
}

/* Settings > Files: stored files by page, a deletion, a USB scan and import. */
#define FILES_PAGE_ONE                                                                             \
    "FILES\t13\t3145728\t1073741824\t5000000000\t1\tA.sfc\t1048576\tB.sfc\t10\tC.sfc\t10\tD."      \
    "sfc\t10"                                                                                      \
    "\tE.sfc\t10\tF.sfc\t10\tG.sfc\t10\tH.sfc\t10\tI.sfc\t10\tJ.sfc\t10\tK.sfc\t10\tL.sfc\t10"
/* An application's Start with the car: after its own settings, switched at once,
 * paused after failed automatic starts (PROTOCOL.md, "Autostart"). */
static void test_autostart_setting(void) {
    UiController ui;
    UiView v;
    loaded(&ui, "APPS\t1\tdemo", "RUNNING\t1\tdemo");
    options(&ui, "SETTINGS demo live", TEST_SETTINGS);
    v = view(&ui);
    CHECK(v.itemCount == 4 && !strcmp(v.items[1], "Start with the car") &&
          !strcmp(v.itemValue[1], "off") && !strcmp(v.items[2], "Stop demo") &&
          !strcmp(v.items[3], "Uninstall demo"));
    CHECK(ui.autostartItem() == 1 && ui.stopItem() == 2 && ui.uninstallItem() == 3 &&
          !view_contains(&ui, "App shortcut"));
    press(&ui, nbt::gui::KeyDown, 1);
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "AUTOSTART demo on", "OK");
    exchange(
        &ui, "SETTINGS demo live",
        "SETTINGS\t1\trestart+autostart\tbackground|Background color|blue|blue,red,green,black");
    v = view(&ui);
    CHECK(ui.screen == nbt::gui::Settings && ui.focus == ui.autostartItem());
    CHECK(!strcmp(v.items[1], "Start with the car") && !strcmp(v.itemValue[1], "on") &&
          !view_contains(&ui, "Paused"));
    /* Paused: the page says how to resume; switching it off is still possible. */
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "AUTOSTART demo off", "OK");
    exchange(&ui, "SETTINGS demo live",
             "SETTINGS\t1\trestart+autostart-paused\tbackground|Background "
             "color|blue|blue,red,green,black");
    CHECK(!strcmp(view(&ui).items[1], "Start with the car") &&
          !strcmp(view(&ui).itemValue[1], "on"));
    CHECK(view_contains(&ui, "Paused after failed starts: start demo once from here"));
    /* A refused switch says so and shows the page as the worker has it. */
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "AUTOSTART demo off", "ERR settings");
    CHECK(!strcmp(view(&ui).toast, "Cannot save the setting"));
    exchange(&ui, "SETTINGS demo live", TEST_SETTINGS);
    CHECK(!strcmp(view(&ui).items[1], "Start with the car") &&
          !strcmp(view(&ui).itemValue[1], "off"));
    /* Stop keeps working below them. */
    press(&ui, nbt::gui::KeyDown, 1);
    CHECK(ui.focus == ui.stopItem());
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "STOP demo", "OK");
    /* The manager's own page has no such row; an unknown flag is a protocol error. */
    UiController manager;
    loaded(&manager, "APPS\t1\tdemo", "RUNNING\t0");
    manager_settings(&manager);
    CHECK(!view_contains(&manager, "Start with the car"));
    UiController bad;
    loaded(&bad, "APPS\t1\tdemo", "RUNNING\t0");
    press(&bad, nbt::gui::KeyOption, 1);
    {
        Request request;
        CHECK(bad.nextRequest(now, request) == 1 && !strcmp(request.command, "SETTINGS demo live"));
        CHECK(bad.reply("SETTINGS\t0\trestart+autostart+shortcut4", now) == -1);
        CHECK(bad.screen == nbt::gui::Error && bad.fatal);
    }
}

static void test_files_screens(void) {
    UiController ui;
    UiView v;
    loaded(&ui, "APPS\t1\tsnes", "RUNNING\t0");
    options(&ui, "SETTINGS snes live", "SETTINGS\t0\trestart+files");
    v = view(&ui);
    CHECK(v.itemCount == 3 && !strcmp(v.items[0], "Start with the car") &&
          !strcmp(v.itemValue[0], "off") && !strcmp(v.items[1], "Files") &&
          !strcmp(v.items[2], "Uninstall snes"));
    press(&ui, nbt::gui::KeyDown, 1);
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "FILES snes first", FILES_PAGE_ONE);
    v = view(&ui);
    CHECK(ui.screen == nbt::gui::Files && !strcmp(v.title, "snes: files"));
    CHECK(view_contains(&ui, "13 files, 3.0 MB of 1.0 GB used"));
    CHECK(v.itemCount == 14 && !strcmp(v.items[0], "Import from a USB stick") &&
          !strcmp(v.items[1], "A.sfc") && !strcmp(v.itemValue[1], "1.0 MB") &&
          !strcmp(v.items[2], "B.sfc") && !strcmp(v.itemValue[2], "1 KB") &&
          !strcmp(v.items[13], "More files"));
    /* The next page, then back to the first. */
    while (ui.focus < 13) {
        press(&ui, nbt::gui::KeyDown, 1);
    }
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "FILES snes next", "FILES\t13\t3145728\t1073741824\t5000000000\t0\tM.sfc\t2048");
    v = view(&ui);
    CHECK(v.itemCount == 2 && !strcmp(v.items[1], "M.sfc") && !strcmp(v.itemValue[1], "2 KB") &&
          ui.focus == 0);
    press(&ui, nbt::gui::KeyBack, 1);
    exchange(&ui, "FILES snes first", FILES_PAGE_ONE);
    /* Deleting asks first, No focused. */
    press(&ui, nbt::gui::KeyDown, 1);
    press(&ui, nbt::gui::KeySelect, 1);
    v = view(&ui);
    CHECK(ui.screen == nbt::gui::FileDelete && !strcmp(v.title, "Delete A.sfc?") && v.focus == 0);
    CHECK(!strcmp(v.items[0], "No") && !strcmp(v.items[1], "Yes, delete"));
    press(&ui, nbt::gui::KeySelect, 1);
    CHECK(ui.screen == nbt::gui::Files && ui.focus == 1 && !ui.queued);
    press(&ui, nbt::gui::KeySelect, 1);
    press(&ui, nbt::gui::KeyDown, 1);
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "FILES DELETE snes 0", "OK");
    CHECK(ui.screen == nbt::gui::Files && !strcmp(view(&ui).toast, "A.sfc deleted"));
    exchange(&ui, "FILES snes first", "FILES\t0\t0\t1073741824\t5000000000\t0");
    CHECK(view_contains(&ui, "No files yet") && view(&ui).itemCount == 1);
    /* From a USB stick: a scan polled once a second, then the files found. */
    press(&ui, nbt::gui::KeySelect, 1);
    CHECK(ui.screen == nbt::gui::UsbFiles && view(&ui).spinner && !view(&ui).busy);
    exchange(&ui, "FILES SCAN snes", "OK");
    CHECK(view_contains(&ui, "Looking for files on USB sticks") && view(&ui).itemCount == 0);
    exchange(&ui, "FILES USB snes 0", "USB\tscanning\t-\t0\t0\t0\t0");
    idle(&ui); // the next poll waits a second
    now += nbt::gui::kPollMs;
    exchange(&ui, "FILES USB snes 0",
             "USB\tscanned\t-\t0\t0\t0\t2\tB.sfc\t512\t0\tC.smc\t2097152\t1");
    v = view(&ui);
    CHECK(view_contains(&ui, "2 found") && v.itemCount == 3 && !v.busy);
    CHECK(!strcmp(v.items[0], "Import all (2)") && !strcmp(v.items[1], "B.sfc") &&
          !strcmp(v.itemValue[1], "1 KB") && !strcmp(v.items[2], "C.smc") &&
          !strcmp(v.itemValue[2], "on the car"));
    now += nbt::gui::kPollMs;
    idle(&ui); // scanned: no more polls
    press(&ui, nbt::gui::KeyDown, 1);
    press(&ui, nbt::gui::KeyDown, 1);
    press(&ui, nbt::gui::KeySelect, 1); // already on the car: nothing to do
    CHECK(!ui.queued);
    press(&ui, nbt::gui::KeyUp, 1);
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "FILES IMPORT snes 0", "OK");
    exchange(&ui, "FILES USB snes 0",
             "USB\timporting\t-\t0\t1\t40\t2\tB.sfc\t512\t0\tC.smc\t2097152\t1");
    v = view(&ui);
    CHECK(view_contains(&ui, "Importing 1 of 1") && v.progress == 40 && v.busy && ui.updating());
    now += nbt::gui::kPollMs;
    exchange(&ui, "FILES USB snes 0",
             "USB\tfailed\tquota\t0\t1\t0\t3\tB.sfc\t512\t0\tC.smc\t2097152\t1\tTekken 3/\t512\t0");
    CHECK(view_contains(&ui, "Import stopped: the space for this application is full"));
    CHECK(ui.screen == nbt::gui::UsbFiles && view(&ui).itemCount == 4); /* a game folder lists */
    CHECK(!ui.updating());
    /* Back on the files, refreshed; a refused scan says why. */
    press(&ui, nbt::gui::KeyBack, 1);
    exchange(&ui, "FILES snes first", "FILES\t1\t512\t1073741824\t5000000000\t0\tB.sfc\t512");
    CHECK(ui.screen == nbt::gui::Files && view(&ui).itemCount == 2);
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "FILES SCAN snes", "ERR busy");
    CHECK(view_contains(&ui, "Import stopped: Busy; try again in a moment"));
    press(&ui, nbt::gui::KeyBack, 1);
    exchange(&ui, "FILES snes first", "FILES\t1\t512\t1073741824\t5000000000\t0\tB.sfc\t512");
    /* Game folders ("<folder>/") and UTF-8 names list as they are. */
    press(&ui, nbt::gui::KeyBack, 1);
    CHECK(ui.screen == nbt::gui::Settings && ui.focus == ui.filesItem());
    press(&ui, nbt::gui::KeySelect, 1);
    exchange(&ui, "FILES snes first",
             "FILES\t2\t1024\t1073741824\t5000000000\t0\tPok\xc3\xa9mon.sfc\t512\tTekken 3/\t512");
    CHECK(ui.screen == nbt::gui::Files && view(&ui).itemCount == 3);
    /* Back to Settings, on the Files entry; a garbled listing is a protocol error. */
    press(&ui, nbt::gui::KeyBack, 1);
    CHECK(ui.screen == nbt::gui::Settings && ui.focus == ui.filesItem() && !ui.queued);
    press(&ui, nbt::gui::KeySelect, 1);
    {
        Request request;
        CHECK(ui.nextRequest(now, request) == 1 && !strcmp(request.command, "FILES snes first"));
        CHECK(ui.reply("FILES\t1\t512\t1073741824\t5000000000\t0\t../x.sfc\t1", now) == -1);
        CHECK(ui.screen == nbt::gui::Error && ui.fatal);
    }
    /* An application without files has no entry; sizes are written in the car's language. */
    loaded(&ui, "APPS\t1\tdemo", "RUNNING\t0");
    options(&ui, "SETTINGS demo live", "SETTINGS\t0\trestart");
    CHECK(view(&ui).itemCount == 2 &&
          !view_contains(&ui, "Files")); /* Start with the car, Uninstall */
    char size[32];
    nbt::gui::setCurrentLanguage(nbt::model::LangFr);
    nbt::gui::formatSize(UINT64_C(3) << 20, size, sizeof(size));
    CHECK(!strcmp(size, "3,0 Mo"));
    nbt::gui::setCurrentLanguage(nbt::model::LangEn);
    nbt::gui::formatSize(UINT64_C(5) << 30, size, sizeof(size));
    CHECK(!strcmp(size, "5.0 GB"));
}

static void test_polish_behaviors(void) {
    UiView v;
    v.setErrorMessage("boom");
    CHECK(v.valid() && v.screen == nbt::gui::Error && !strcmp(v.title, "NBT App Manager") &&
          v.progress == -1 && v.stepProgress == -1 && v.countdown == -1 && !v.spinner &&
          !strcmp(v.lines[0], "boom"));
    v.setLoadingMessage("Starting");
    CHECK(v.valid() && v.screen == nbt::gui::Loading && !strcmp(v.title, "NBT App Manager") &&
          v.progress == -1 && v.stepProgress == -1 && v.countdown == -1 && v.spinner == 1 &&
          !strcmp(v.lines[0], "Starting"));

    // Live theme preview on Choice before saving.
    UiController themeUi;
    loaded(&themeUi, "APPS\t1\ttest", "RUNNING\t0");
    nbt::gui::setCurrentCarTheme(nbt::model::ThemeMini);
    nbt::gui::setCurrentTheme(nbt::model::ThemeMini);
    press(&themeUi, nbt::gui::KeyDown, 1);
    press(&themeUi, nbt::gui::KeySelect, 1);
    exchange(&themeUi, "SETTINGS manager live",
             "SETTINGS\t1\trestart\ttheme|Theme|auto|auto,bmw,mini,supra");
    themeUi.focus = nbt::gui::SectionDisplay;
    press(&themeUi, nbt::gui::KeySelect, 1);
    press(&themeUi, nbt::gui::KeySelect, 1); // Choice: Theme
    CHECK(themeUi.screen == nbt::gui::Choice && view(&themeUi).theme == nbt::model::ThemeMini);
    press(&themeUi, nbt::gui::KeyDown, 1);
    CHECK(view(&themeUi).theme == nbt::model::ThemeBmw);
    press(&themeUi, nbt::gui::KeyDown, 1);
    CHECK(view(&themeUi).theme == nbt::model::ThemeMini);
    press(&themeUi, nbt::gui::KeyDown, 1);
    CHECK(view(&themeUi).theme == nbt::model::ThemeSupra);
    nbt::gui::setCurrentCarTheme(-1);
    nbt::gui::setCurrentTheme(nbt::model::ThemeBmw);

    // First-install Result: "Application installed", auto-close hint, OK + Open launching app.
    UiController installUi;
    loaded(&installUi, "APPS\t1\tfresh", "RUNNING\t0");
    open_session(&installUi, "SESSION lo 0", "SESSION\t127.0.0.1:4567");
    exchange(&installUi, "STATUS", "STATUS\t1\t-\t-\t-\t0\t-\tReady for upload");
    poll_status(&installUi,
                "STATUS\t2\tfresh\t-\tv1\t1\t" DIGEST_A "\tPackage verified; approve in iDrive");
    press(&installUi, nbt::gui::KeyUp, 1);
    press(&installUi, nbt::gui::KeySelect, 1);
    exchange(&installUi, "APPROVE " DIGEST_A " normal", "OK installing");
    poll_status(&installUi, "STATUS\t4\tfresh\tv1\t-\t0\t-\tApplication installed");
    v = view(&installUi);
    CHECK(installUi.screen == nbt::gui::Result && installUi.resultCanLaunch() &&
          !strcmp(v.title, "Application installed") && v.itemCount == 2 &&
          !strcmp(v.items[0], "OK") && !strcmp(v.items[1], "Open") &&
          !strcmp(v.hint, "Closes automatically \xC2\xB7 Turn to keep open"));
    press(&installUi, nbt::gui::KeyUp, 1);
    CHECK(installUi.focus == 1);
    press(&installUi, nbt::gui::KeySelect, 1); // the list first (test_open_after_install)
    CHECK(installUi.screen == nbt::gui::Apps && installUi.queued == nbt::gui::R_LIST &&
          installUi.startAfterList && !strcmp(installUi.target, "fresh") &&
          !strcmp(installUi.launching, "fresh"));
}

int main(void) {
    test_press_during_poll();
    test_polish_behaviors();
    test_files_screens();
    test_autostart_setting();
    test_application_status();
    test_main_menu_and_banner();
    test_push_starts();
    test_application_needing_an_update();
    test_service_rows();
    test_hidden_applications();
    test_hold_stops_and_option_opens_settings();
    test_stop_failures();
    test_uninstall();
    test_new_application();
    test_application_on_the_panel_ends();
    test_open_after_install();
    test_shortcut_launch_screen();
    test_install_flow();
    test_upload_progress();
    test_upload_named();
    test_update_run();
    test_update_batch();
    test_older_and_reject();
    test_package_change_requires_new_review();
    test_pairing_exits();
    test_pairing_timeout();
    test_idle_usb_does_not_block_menu();
    test_phone_link();
    test_usb_pairing();
    test_setup_and_idrive_restart();
    test_tools_menu();
    test_self_test();
    test_manager_update_review();
    test_manager_update_restarts();
    test_manager_update_waits_for_its_phone_only();
    test_trial_dialog_closes_as_the_check_ends();
    test_shortcut_names_question();
    test_shortcuts_section();
    test_review_after_a_hold_stop();
    test_settings_sections();
    test_pairing_wifi();
    test_pairing_connection_mode();
    test_wifi_pairing_failure_is_said();
    test_add_phone_refusals_change_the_screen();
    test_error_result_after_an_install_stays();
    test_stop_after_a_rejected_package();
    test_wifi_name_beyond_ascii();
    test_malformed_replies();
    test_errors_and_misuse();
    test_app_settings();
    test_gamepad_dots();
    test_status_page();
    test_rendering();
    test_pairing_qr();
    test_quarantine_unblock_and_abort_app();
    return 0;
}
