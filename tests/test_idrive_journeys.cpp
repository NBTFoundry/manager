// SPDX-License-Identifier: MPL-2.0
/* Drives with an application on the screen, seen from the driver's seat (idrive_scene.hpp). One
 * per process: the plugin starts once in iDrive. tests/test_idrive_journeys.py runs each. */
#include "idrive_scene.hpp"

#include "nbt/platform/unit.hpp"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

using namespace scene;

namespace {

void expect(const char *what, const std::string &want, int line) {
    const std::string got = seen();
    if (got != want) {
        fprintf(stderr, "line %d, %s:\n  the panel showed %s\n  and should have %s\n", line, what,
                got.c_str(), want.c_str());
        showLog();
        exit(1);
    }
}
#define SEEN(what, want) expect(what, want, __LINE__)
#define CHECK(condition)                                                                           \
    do {                                                                                           \
        if (!(condition)) {                                                                        \
            fprintf(stderr, "line %d, panel %s: %s\n%s\n", __LINE__, panel().c_str(), #condition,  \
                    steps.c_str());                                                                \
            showLog();                                                                             \
            exit(1);                                                                               \
        }                                                                                          \
    } while (0)

// A random drive's steps, for the one who reads a failure.
std::string steps;
__attribute__((format(printf, 1, 2))) void say(const char *format, ...) {
    char text[64];
    va_list list;
    va_start(list, format);
    vsnprintf(text, sizeof(text), format, list);
    va_end(list);
    steps += std::string(text) + " [" + panel() + "]; ";
}

void menuOpens() {
    entry();
    run(10000);
    SEEN("App Manager selected", "idrive empty menu");
    closeMenu();
    run(3000);
    SEEN("the menu closed", "menu empty idrive");
    CHECK(opened() == 1);
}

void androidAuto() {
    open("android-auto");
    run(5000);
    SEEN("Android Auto opened", "idrive android-auto");
    CHECK(told("android-auto", "held"));
}

void callWithTheKnob() {
    androidAuto();
    call(true);
    run(3000);
    CHECK(push()); // accepted
    run(10000);
    CHECK(push()); // ended
    call(false);
    run(5000);
    SEEN("a call over Android Auto", "android-auto call empty android-auto");
}

/* iDrive goes on to a screen of its own after the call: the application comes back all the same. */
void callThenIdrive() {
    androidAuto();
    comesBackToOurs(false);
    call(true);
    run(3000);
    CHECK(push());
    run(10000);
    CHECK(push());
    call(false);
    run(5000);
    SEEN("a call over Android Auto", "android-auto call idrive android-auto");
}

/* MENU during the call is the driver's choice: iDrive's menu stays. */
void callThenMenu() {
    androidAuto();
    call(true);
    run(3000);
    CHECK(key(Menu, true));
    run(100);
    CHECK(key(Menu, false));
    run(5000);
    call(false);
    run(30000);
    SEEN("MENU during a call", "android-auto call idrive");
}

/* Into reverse and out again at once, before the application was told. */
void shortReverse() {
    androidAuto();
    comesBackToOurs(false);
    reverse(true);
    run(400);
    reverse(false);
    run(5000);
    SEEN("a short reverse", "android-auto idrive android-auto"); // over before it stepped aside
}

/* Android Auto starts with the car, which the driver is backing out: the camera is seen, and
 * Android Auto once out of reverse. It stayed over the camera until then (to 0.60.12). */
void opensInReverse(unsigned after) {
    comesBackToOurs(false);
    if (after) {
        open("android-auto");
        run(after);
        reverse(true);
    } else {
        reverse(true);
        run(5000);
        CHECK(panel() == "camera");
        open("android-auto");
    }
    run(1600);
    CHECK(panel() == "camera");
    run(20000);
    CHECK(panel() == "camera");
    reverse(false);
    run(5000);
    CHECK(panel() == "android-auto");
    CHECK(told("android-auto", "held"));
}
void opensWhileReversing() {
    opensInReverse(0);
}
void opensThenReverse() {
    opensInReverse(200);
}

/* An application chosen in App Manager while the parking sensors beep: no camera, it opens. */
void chosenWithSensors() {
    entry();
    run(3000);
    sensors(true);
    run(2000);
    open("android-auto");
    run(700);
    closeMenu(); // for the application, once it has asked
    run(5000);
    SEEN("Android Auto chosen on the menu", "idrive empty menu android-auto");
    CHECK(told("android-auto", "held"));
}

/* As reverse ends the driver opens App Manager: it stays, however long its start takes. */
void reverseThenMenu() {
    androidAuto();
    comesBackToOurs(false);
    menuStartsIn(4000);
    reverse(true);
    run(8000);
    reverse(false);
    run(200);
    entry();
    run(30000);
    SEEN("App Manager opened as reverse ends", "android-auto camera idrive empty menu");
}

/* As reverse ends another application opens: it stays. */
void reverseThenOther() {
    androidAuto();
    comesBackToOurs(false);
    reverse(true);
    run(8000);
    reverse(false);
    open("gauges");
    run(30000);
    SEEN("Gauges opened as reverse ends", "android-auto camera idrive gauges");
    CHECK(told("gauges", "held"));
}

/* A game on the menu's panel comes back after reverse, by the note the menu leaves; one the menu
 * noted too late is not started by the next reverse, without a game. */
void gameComesBack() {
    entry();
    run(3000);
    play("doom");
    (void)seen();
    reverse(true);
    run(8000);
    reverse(false);
    run(5000);
    SEEN("reverse over a game", "doom camera empty menu doom");
    notesIn(5000);
    reverse(true);
    run(8000);
    reverse(false);
    run(5000);
    SEEN("a note too late", "doom camera empty idrive");
    entry();
    run(3000);
    (void)seen();
    reverse(true);
    run(8000);
    reverse(false);
    run(15000);
    SEEN("reverse over the menu", "menu camera empty idrive");
}

/* iDrive stops answering with an application on the screen: the application is told, and once
 * iDrive answers again App Manager opens at the first press. */
void idriveHangs() {
    androidAuto();
    frozen(true);
    slips();
    run(8000);
    CHECK(told("android-auto", "aside"));
    frozen(false);
    run(3000);
    (void)seen();
    entry();
    run(4000);
    SEEN("App Manager after iDrive stood still", "idrive empty menu");
}

/* A popup of iDrive's own takes the entry's event: the menu comes over the plugin's popup, which
 * iDrive is slow to show. */
void entryOverPopup() {
    ignores(52);
    popupTakes(600);
    entry();
    run(8000);
    // The plugin's popup is for NBT EVO alone: elsewhere the menu shows over iDrive's screen.
    SEEN("App Manager under a popup of iDrive's",
         nbt::platform::keysReachIdrive() ? "idrive menu" : "idrive empty menu");
}

/* The phone opens App Manager over iDrive's screen; without the shim iDrive is held first. */
void phoneOpens() {
    phone();
    run(10000);
    SEEN("App Manager opened from the phone",
         nbt::platform::keysReachIdrive() ? "idrive empty menu" : "idrive menu");
    CHECK(opened() == 1);
}

/* NBT's iDrive refuses a focus event after ten uses: the thirtieth opening is as the first. */
void menuThirtyTimes() {
    for (int i = 0; i < 30; ++i) {
        entry();
        run(5000);
        SEEN("App Manager selected again", "idrive empty menu");
        closeMenu();
        run(3000);
        SEEN("the menu closed again", "menu empty idrive");
    }
}

/* BACK held leaves an application: App Manager in its place, no screen of iDrive's between. */
void leftWithBack(unsigned afterMs) {
    androidAuto();
    CHECK(!key(Back, true));
    run(1500);
    letGo("android-auto");
    run(afterMs);
    (void)key(Back, false);
    run(30000);
    SEEN("BACK held in Android Auto", "android-auto empty menu");
    CHECK(opened() == 1);
}
void leftWithBackDown() {
    leftWithBack(800);
}
void leftWithBackUp() {
    leftWithBack(0);
}

/* A drive nobody thought of: what the driver, the car and the phone can do next, drawn from a seed.
 * Whatever the order, the camera is seen in reverse, iDrive gets MENU on its own screens, no empty
 * screen stays and App Manager opens. */
unsigned seed = 1;
unsigned draw(unsigned below) {
    seed = seed * 1103515245u + 12345u;
    return (seed >> 16) % below;
}
bool is(const char *shown) {
    return panel() == shown;
}

void someTime() {
    static const unsigned kTimes[] = {50, 200, 400, 1000, 1700, 3000, 6000, 15000};
    const unsigned ms = kTimes[draw(sizeof(kTimes) / sizeof(kTimes[0]))];
    say("%u ms", ms);
    run(ms);
}

void carIsDone(bool camera, bool calling) {
    if (camera) {
        reverse(false);
    }
    if (calling) {
        call(false);
    }
}

void anyDrive() {
    bool camera = false, calling = false;
    for (unsigned left = 12 + draw(20); left; --left) {
        const char *const app = draw(2) ? "android-auto" : "gauges";
        switch (draw(14)) {
        case 0:
        case 1:
            if (is("idrive")) {
                say("%s opens", app);
                open(app);
            }
            break;
        case 2:
            if (is(app)) {
                say("%s ends", app);
                letGo(app);
            }
            break;
        case 3:
            if (is("idrive")) {
                say("App Manager selected");
                entry();
            }
            break;
        case 4:
            if (is("menu")) {
                say("the menu closed");
                closeMenu();
            }
            break;
        case 5:
            if (is("menu")) {
                say("a game");
                play("doom");
            }
            break;
        case 6:
        case 7:
            if (!calling) {
                camera = !camera;
                say("reverse %d", camera);
                reverse(camera);
            }
            break;
        case 8:
            if (!camera) {
                calling = !calling;
                say("call %d", calling);
                call(calling);
            }
            break;
        case 9: {
            const Key which = draw(3) ? Back : Menu;
            // BACK on the empty screen an application left is for App Manager (gui::HeldBack).
            const bool own =
                is("idrive") || is("camera") || is("call") || (which == Menu && is("empty"));
            say(which == Menu ? "MENU" : "BACK");
            const bool got = key(which, true);
            run(100);
            (void)key(which, false);
            CHECK(got || !own);
            break;
        }
        case 10:
            say("the phone");
            phone();
            break;
        case 11: {
            static const unsigned kHangs[] = {300, 1500, 5000, 12000};
            const unsigned ms = kHangs[draw(4)];
            say("iDrive answers nothing for %u ms", ms);
            frozen(true);
            run(ms);
            frozen(false);
            break;
        }
        case 12: {
            const bool refuses = draw(2) != 0;
            say("iDrive %s the entry's event", refuses ? "refuses" : "takes");
            ignores(refuses ? 52 : 0);
            popupTakes(draw(2) ? 40 : 600);
            break;
        }
        default:
            comesBackToOurs(draw(2) != 0);
        }
        someTime();
        if (camera) {
            run(3000);
            CHECK(is("camera"));
        }
    }
    say("the car is done");
    carIsDone(camera, calling);
    run(40000);
    CHECK(!is("empty"));
    for (const char *app : {"android-auto", "gauges"}) {
        CHECK(!is(app) || told(app, "held")); // it gets the keys and the touches
    }
    if (is("idrive")) {
        say("App Manager selected");
        entry();
        run(10000);
        CHECK(is("menu"));
    }
}

const struct {
    const char *name;
    void (*drive)();
} kJourneys[] = {
    {"menu", &menuOpens},
    {"menu-30", &menuThirtyTimes},
    {"phone", &phoneOpens},
    {"call-knob", &callWithTheKnob},
    {"call-idrive", &callThenIdrive},
    {"call-menu", &callThenMenu},
    {"reverse-short", &shortReverse},
    {"reverse-open", &opensWhileReversing},
    {"reverse-opened", &opensThenReverse},
    {"sensors-chosen", &chosenWithSensors},
    {"reverse-menu", &reverseThenMenu},
    {"reverse-other", &reverseThenOther},
    {"reverse-game", &gameComesBack},
    {"idrive-hangs", &idriveHangs},
    {"entry-popup", &entryOverPopup},
    {"back-down", &leftWithBackDown},
    {"back-up", &leftWithBackUp},
    {"any", &anyDrive},
};

} // namespace

int main(int argc, char **argv) {
    const char *slash = strrchr(argv[0], '/');
    clearenv(); // iDrive's is short
    setenv("PATH", "/usr/bin:/bin", 1);
    setenv("NBT_TEST_CAPTURE_EXE", slash ? slash + 1 : argv[0], 1); // the shim: this is iDrive
    for (size_t i = 0; argc > 1 && i < sizeof(kJourneys) / sizeof(kJourneys[0]); ++i) {
        if (!strcmp(argv[1], kJourneys[i].name)) {
            if (argc > 2) {
                nbt::platform::selectUnit(*nbt::platform::unitOf(argv[2]));
            }
            seed = argc > 3 ? static_cast<unsigned>(atoi(argv[3])) : 1;
            start();
            kJourneys[i].drive();
            CHECK(!errors());
            if (argc > 4) { // all it did, to compare two builds
                fprintf(stderr, "%s\n%s\n", steps.c_str(), seen().c_str());
                showLog();
            }
            end();
            puts("ok");
            return 0;
        }
    }
    fprintf(stderr, "usage: %s <journey> [unit] [seed] [log]\n", argv[0]);
    return 2;
}
