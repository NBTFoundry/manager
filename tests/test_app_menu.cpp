// SPDX-License-Identifier: MPL-2.0
#include "nbt/gui/app_hint.hpp"
#include "nbt/gui/app_icons.hpp"
#include "nbt/gui/file_work.hpp"
#include "nbt/gui/menu_keys.hpp"
#include "nbt/gui/settings_sections.hpp"
#include "nbt/gui/ui_controller.hpp"
#include "nbt/platform/unit.hpp"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

using namespace nbt::gui;

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        if (!(condition)) {                                                                        \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition);                        \
            exit(1);                                                                               \
        }                                                                                          \
    } while (0)

static void inventory(UiController &ui, const char *apps) {
    ui.outstanding = R_LIST;
    CHECK(!ui.reply(apps, 1));
    ui.queued = R_NONE;
    ui.go(Apps);
}

static void order(UiController &ui, const char *a, const char *b, const char *c) {
    CHECK(!strcmp(ui.apps[ui.appMenu.appAt(0, ui.appCount)], a));
    CHECK(!strcmp(ui.apps[ui.appMenu.appAt(1, ui.appCount)], b));
    CHECK(!strcmp(ui.apps[ui.appMenu.appAt(2, ui.appCount)], c));
}

static void hold(UiController &ui, Key key) {
    CHECK(ui.press(key) == 1);
    ui.clockMs += kHoldMs;
    advanceHold(ui, ui.clockMs);
    ui.release(key);
}

static void put(const std::string &path, const std::string &text) {
    FILE *f = fopen(path.c_str(), "w");
    CHECK(f && fwrite(text.data(), 1, text.size(), f) == text.size() && !fclose(f));
    CHECK(!chmod(path.c_str(), 0600));
}

/* crash-intake #79: names read after the list was shown, from a slow disk. The applications
 * are ordered by name all the same, the cursor stays on its application, and the driver's own
 * order is not written with the ids' one. */
static void lateNames() {
    char tmp[] = "/tmp/nbt-app-menu-XXXXXX";
    CHECK(mkdtemp(tmp));
    const std::string root(tmp);
    for (const char *dir : {"/manager", "/state", "/state/manager", "/apps"}) {
        CHECK(!mkdir((root + dir).c_str(), 0700));
    }
    const char *named[][2] = {{"aaa", "Zulu"}, {"bbb", "Mike"}, {"ccc", "Alpha"}};
    for (const auto &app : named) {
        const std::string home = root + "/apps/" + app[0], state = root + "/state/" + app[0];
        for (const std::string &dir : {home, home + "/assets", home + "/assets/nbt", state}) {
            CHECK(!mkdir(dir.c_str(), 0700));
        }
        put(state + "/installed",
            "NBTSTATE1\nsequence=00000000000000000001\nhighwater=00000000000000000001\n"
            "version=v1\nsha256=" +
                std::string(64, '0') + "\n");
        put(home + "/assets/nbt/name.txt", std::string(app[1]) + "\n");
    }
    const std::string saved = "icons\nccc\n"; // the driver's order, of one application so far
    put(root + "/manager/app-menu", saved);
    UiController ui;
    ui.appMenu.start(root.c_str());
    fileWaitBudget(50);
    setenv("NBT_TEST_SLOW_FILES_MS", "300", 1);
    inventory(ui, "APPS\t3\taaa\tbbb\tccc");
    order(ui, "ccc", "aaa", "bbb"); // by id, for now
    ui.focus = 1;                   // on aaa
    ui.appMenu.poll(ui);
    order(ui, "ccc", "aaa", "bbb");
    for (unsigned i = 0; i < 1000 && appIconsReading(); ++i) {
        UiView view;
        CHECK(ui.view(view).ok());
        ui.appMenu.poll(ui);
        usleep(10000);
    }
    ui.appMenu.poll(ui);
    order(ui, "ccc", "bbb", "aaa");
    CHECK(ui.focus == 2);
    unsetenv("NBT_TEST_SLOW_FILES_MS");
    fileWaitBudget(20000);
    CHECK(fileFinish(20000));
    FILE *f = fopen((root + "/manager/app-menu").c_str(), "r");
    char text[64] = "";
    CHECK(f && fread(text, 1, sizeof(text) - 1, f) && !fclose(f));
    CHECK(!strcmp(text, "icons\nccc\nbbb\naaa\n"));
    CHECK(!system(("rm -rf " + root).c_str()));
}

int main() {
    lateNames();
    const unsigned columns[] = {1, 1, 2, 3, 4, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5};
    for (size_t i = 0; i < sizeof(columns) / sizeof(columns[0]); ++i) {
        CHECK(appColumns(i) == columns[i]);
    }
    char tmp[] = "/tmp/nbt-app-menu-XXXXXX";
    CHECK(mkdtemp(tmp));
    const std::string root(tmp), manager = root + "/manager", state = root + "/state",
                                 stateManager = state + "/manager",
                                 preference = manager + "/app-menu";
    CHECK(!mkdir(manager.c_str(), 0700) && !mkdir(state.c_str(), 0700) &&
          !mkdir(stateManager.c_str(), 0700));
    const char apps[] = "APPS\t3\tsnes9x\tdoom\tandroid-auto";
    UiController ui;
    ui.appMenu.start(root.c_str());
    inventory(ui, apps);
    CHECK(ui.appMenu.icons());
    order(ui, "android-auto", "doom", "snes9x");

    ui.running[ui.appIndex("android-auto")] = 1;
    strcpy(ui.appStatus[ui.appIndex("android-auto")], "Connecting");
    UiView view;
    CHECK(ui.view(view).ok() && view.appGrid && view.appActive[0] &&
          strstr(view.lines[0], "Connecting"));
    // The first openings say what OPTION and holding do.
    CHECK(ui.appMenu.hint() && strstr(view.appControls, "OPTION: settings") &&
          strstr(view.appControls, "Hold OPTION: stop") &&
          strstr(view.appControls, "Hold knob: move"));
    // A held push fills a line on its tile, a short one shows nothing.
    CHECK(ui.press(KeySelect) == 1 && ui.view(view).ok() && !view.holdMs);
    ui.clockMs += kHoldLineMs;
    CHECK(ui.view(view).ok() && view.holdMs == kHoldMs - kHoldLineMs);
    ui.clockMs += kHoldMs - kHoldLineMs;
    advanceHold(ui, ui.clockMs);
    ui.release(KeySelect);
    CHECK(ui.appMenu.picked() && ui.queued == R_NONE && ui.view(view).ok() && !view.holdMs);
    CHECK(ui.press(KeyDown) == 1);
    order(ui, "doom", "android-auto", "snes9x");
    CHECK(ui.press(KeyBack) == 1);
    order(ui, "android-auto", "doom", "snes9x");
    CHECK(!ui.appMenu.picked() && ui.focus == 0);

    CHECK(ui.press(KeyOption) == 1 && ui.queued == R_NONE);
    CHECK(ui.release(KeyOption) == 1 && ui.queued == R_SETTINGS);
    CHECK(!strcmp(ui.settingsApp, "android-auto"));
    ui.queued = R_NONE;
    CHECK(ui.press(KeyOption) == 1);
    ui.clockMs += kHoldLineMs;
    CHECK(ui.view(view).ok() && view.holdWarn && view.holdMs == kHoldMs - kHoldLineMs &&
          !view.modal.shown && strstr(view.lines[0], "Keep holding OPTION to stop it"));
    ui.clockMs += kHoldMs - kHoldLineMs;
    advanceHold(ui, ui.clockMs);
    ui.release(KeyOption);
    CHECK(ui.queued == R_STOP && !strcmp(ui.target, "android-auto"));
    ui.queued = R_NONE;

    // Where OPTION is iDrive's, the knob reaches the settings: held, then pushed in place.
    nbt::platform::selectUnit(nbt::platform::kOriginalNbt);
    CHECK(ui.view(view).ok() && !strstr(view.appControls, "OPTION") &&
          strstr(view.appControls, "Hold knob: move or settings"));
    hold(ui, KeySelect);
    CHECK(ui.appMenu.picked() && ui.view(view).ok() &&
          strstr(view.appControls, "Push for settings"));
    CHECK(ui.press(KeyDown) == 1 && ui.view(view).ok() &&
          strstr(view.appControls, "Push to place"));
    CHECK(ui.press(KeyUp) == 1 && ui.press(KeySelect) == 1 && !ui.appMenu.picked());
    CHECK(ui.queued == R_SETTINGS && !strcmp(ui.settingsApp, "android-auto"));
    ui.queued = R_NONE;
    CHECK(ui.appMenu.canPick(1));
    nbt::platform::selectUnit(nbt::platform::kEvo);
    CHECK(!ui.appMenu.canPick(1));

    CHECK(ui.press(KeyUp) == 1 && ui.focus == 3);
    CHECK(ui.press(KeyUp) == 1 && ui.focus == 4);
    CHECK(ui.press(KeySelect) == 1 && !ui.appMenu.icons());
    CHECK(ui.press(KeyDown) == 1 && ui.focus == 3);
    CHECK(ui.press(KeyDown) == 1 && ui.focus == 0);
    hold(ui, KeySelect);
    CHECK(ui.appMenu.picked() && ui.queued == R_NONE);
    CHECK(ui.press(KeyDown) == 1 && ui.press(KeySelect) == 1 && !ui.appMenu.picked());
    order(ui, "doom", "android-auto", "snes9x");

    UiController reopened;
    reopened.appMenu.start(root.c_str());
    inventory(reopened, "APPS\t3\tandroid-auto\tdoom\tdiagnostics");
    CHECK(!reopened.appMenu.icons());
    order(reopened, "doom", "android-auto", "diagnostics");
    strcpy(reopened.settingsApp, "manager");
    reopened.go(SettingsSections);
    reopened.focus = kSettingsSections;
    CHECK(reopened.view(view).ok() && !strcmp(view.items[view.focus], "Reset apps order"));
    CHECK(reopened.press(KeySelect) == 1 && reopened.screen == SettingsSections);
    CHECK(reopened.resetOrderConfirm && reopened.view(view).ok() && view.modal.shown &&
          view.modal.itemCount == 2 && view.modal.focus == 0);
    CHECK(reopened.press(KeyDown) == 1 && reopened.press(KeySelect) == 1 &&
          !reopened.resetOrderConfirm);
    order(reopened, "android-auto", "diagnostics", "doom");

    UiController reset;
    reset.appMenu.start(root.c_str());
    inventory(reset, "APPS\t3\tdoom\tandroid-auto\tdiagnostics");
    CHECK(!reset.appMenu.icons());
    order(reset, "android-auto", "diagnostics", "doom");
    reset.focus = 2;
    CHECK(reset.press(KeySelect) == 1 && reset.holding);
    CHECK(reset.appMenu.tap(reset, 1, true) && reset.appMenu.picked() && !reset.holding);
    CHECK(reset.release(KeySelect) == 0 && reset.queued == R_NONE);
    CHECK(reset.appMenu.tap(reset, 0, false) && !reset.appMenu.picked());
    order(reset, "diagnostics", "android-auto", "doom");

    // Opened kHintOpens times, the list no longer says it: its line stays, empty.
    for (unsigned opened = 3; opened < kHintOpens; ++opened) {
        UiController again;
        again.appMenu.start(root.c_str());
        CHECK(again.appMenu.hint());
    }
    UiController quiet;
    quiet.appMenu.start(root.c_str());
    inventory(quiet, "APPS\t1\tdoom");
    CHECK(!quiet.appMenu.hint() && quiet.view(view).ok() && view.lineCount == 1 &&
          !view.lines[0][0] && !view.appControls[0]);
    // With a single app, holding Select does not arm the move hold line.
    CHECK(quiet.press(KeySelect) == 1);
    quiet.clockMs += kHoldLineMs;
    CHECK(quiet.view(view).ok() && !view.holdMs);
    CHECK(quiet.release(KeySelect) == 1);
    CHECK(!unlink((manager + "/app-hints").c_str()));

    CHECK(!unlink(preference.c_str()) && !unlink((stateManager + "/sync").c_str()));
    CHECK(!rmdir(stateManager.c_str()) && !rmdir(state.c_str()) && !rmdir(manager.c_str()) &&
          !rmdir(root.c_str()));
    puts("app-menu-test: OK");
}
