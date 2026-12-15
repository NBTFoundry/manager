// SPDX-License-Identifier: MPL-2.0
// iDrive taking its screen back, in the debug log (nbt/gui/focus_loss.hpp).
#include "nbt/gui/focus_loss.hpp"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        if (!(condition)) {                                                                        \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition);          \
            exit(1);                                                                               \
        }                                                                                          \
    } while (0)
#define CHECK_LINE(line, expected)                                                                 \
    do {                                                                                           \
        if (strcmp(line, expected)) {                                                              \
            fprintf(stderr, "%s:%d: line\n  %s\nexpected\n  %s\n", __FILE__, __LINE__, line,       \
                    expected);                                                                     \
            exit(1);                                                                               \
        }                                                                                          \
    } while (0)

using nbt::gui::FocusLoss;
using nbt::gui::FocusLossCar;
using nbt::gui::ScreenInfo;
using nbt::gui::screenInfoRead;

namespace {

const char kMenu[] = "{\"graphicalContext\":{\"visibleContext\":523,\"focusIndex\":0,"
                     "\"listIndex\":-1,\"widgetType\":\"LT_Table_ID6L_Pad_Title\",\"enabled\":"
                     "\"1\",\"selected\":\"0\",\"menuTitle\":\"Menu\",\"appType\":\"0\","
                     "\"shiftDirections\":\"\",\"scrollDirection\":\"\"}}";

ScreenInfo screen(const char *json) {
    ScreenInfo info;
    CHECK(screenInfoRead(json, info));
    return info;
}

// The manager held from 1 s; iDrive on the plugin's state 50002, a key at 0.5 s.
FocusLoss held(uint64_t keyMs = 500, bool keys = true) {
    FocusLoss loss = FocusLoss();
    loss.observe(20, keys, keyMs, 0); // the entry's list, before the hold
    loss.gained(1000);
    loss.observe(50002, keys, keyMs, 0);
    return loss;
}

const FocusLossCar kDriving = {true, 37, 313000};

bool starts(const char *line, const char *prefix) {
    return !strncmp(line, prefix, strlen(prefix));
}

bool ends(const char *line, const char *suffix) {
    const size_t n = strlen(line), m = strlen(suffix);
    return n >= m && !strcmp(line + n - m, suffix);
}

} // namespace

static void test_screen_info(void) {
    ScreenInfo info = screen(kMenu);
    CHECK(info.context == 523 && info.appType == 0);
    CHECK(!strcmp(info.widget, "LT_Table_ID6L_Pad_Title") && !strcmp(info.title, "Menu"));
    // Unquoted numbers, no title, fields cut to their sizes.
    info = screen("{\"graphicalContext\":{\"visibleContext\":3,\"appType\":12,\"widgetType\":"
                  "\"ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789\",\"menuTitle\":\"M?dia/Radio and a long "
                  "title\"}}");
    CHECK(info.context == 3 && info.appType == 12);
    CHECK(!strcmp(info.widget, "ABCDEFGHIJKLMNOPQRSTUVWXYZ012345"));
    CHECK(!strcmp(info.title, "M?dia/Radio and a long t"));
    info = screen("{\"graphicalContext\":{\"visibleContext\":1171}}");
    CHECK(info.context == 1171 && info.appType == -1 && !info.widget[0] && !info.title[0]);
    // Malformed fields are left out; an unterminated string is cut where it ends.
    info = screen("{\"graphicalContext\":{\"visibleContext\":7,\"appType\":\"1234567\","
                  "\"widgetType\":\"LT_\x01x");
    CHECK(info.appType == -1 && !strcmp(info.widget, "LT_?x"));
    info = screen("{\"graphicalContext\":{\"visibleContext\":7,\"appType\":\"3x\"}}");
    CHECK(info.appType == -1);
    // Not a context: cleared, false.
    CHECK(!screenInfoRead("{\"speedActual\":0}", info));
    CHECK(info.context == -1 && info.appType == -1 && !info.widget[0] && !info.title[0]);
    CHECK(!screenInfoRead(NULL, info) && info.context == -1);
}

// The reported case: iDrive back on a screen of its own while driving, no key.
static void test_unasked(void) {
    FocusLoss loss = held();
    char line[256];
    loss.lost(313400, "manager", kDriving);
    loss.observe(523, true, 500, 0); // the new screen comes after the loss
    CHECK(!loss.poll(314000, NULL, screen(kMenu), line, sizeof(line)));
    CHECK(loss.poll(314900, NULL, screen(kMenu), line, sizeof(line)));
    CHECK_LINE(line, "focus lost (unasked): manager held 312.4 s; screen 50002 -> 523 "
                     "LT_Table_ID6L_Pad_Title app 0 \"Menu\"; speed 37 (0.4 s old); last key "
                     "312.9 s before");
    CHECK(!loss.poll(316000, NULL, screen(kMenu), line, sizeof(line))); // told once
}

// A key read at the poll after the loss still counts when it came before it.
static void test_driver_key(void) {
    FocusLoss loss = held();
    char line[256];
    loss.lost(20000, "gauges", kDriving);
    loss.observe(3, true, 19700, 0);
    CHECK(loss.poll(21500, NULL, screen(kMenu), line, sizeof(line)));
    CHECK(starts(line, "focus lost (driver key): gauges held 19.0 s; screen 50002 -> 523 "));
    CHECK(strstr(line, "; last key 0.3 s before"));
    // One after the loss took nothing: not taken.
    loss = held();
    loss.lost(20000, "gauges", kDriving);
    loss.observe(3, true, 20100, 19500);
    CHECK(loss.poll(21500, NULL, screen(kMenu), line, sizeof(line)));
    CHECK(starts(line, "focus lost (unasked):"));
    CHECK(ends(line, "; last key 19.5 s before; BT media 0.5 s before"));
}

static void test_car_and_unknowns(void) {
    FocusLoss loss = FocusLoss();
    char line[256];
    loss.gained(1000); // no context seen while held, no shim
    const FocusLossCar unknown = {false, 0, 0};
    loss.lost(4000, "manager", unknown);
    ScreenInfo none;
    CHECK(!screenInfoRead(NULL, none));
    CHECK(loss.poll(5500, "reverse or park assist", none, line, sizeof(line)));
    CHECK_LINE(line, "focus lost (car: reverse or park assist): manager held 3.0 s; screen ? -> "
                     "?; speed unknown; keys unknown");
    loss = held(0, false);
    loss.lost(4000, "manager", unknown);
    CHECK(loss.poll(5500, NULL, screen(kMenu), line, sizeof(line)));
    CHECK(starts(line, "focus lost (unknown):") && ends(line, "; keys unknown"));
    loss = held(0);
    loss.lost(4000, "manager", unknown);
    CHECK(loss.poll(5500, NULL, screen(kMenu), line, sizeof(line)));
    CHECK(starts(line, "focus lost (unasked):") && ends(line, "; no key"));
}

// BACK pops iDrive to the parent state at once: the hold goes on, no line.
// The plugin's own release, and a state nothing of ours was shown on, neither.
static void test_not_told(void) {
    FocusLoss loss = held();
    char line[256];
    loss.lost(5000, "manager", kDriving);
    loss.parent(5100);
    CHECK(!loss.poll(7000, NULL, screen(kMenu), line, sizeof(line)));
    // The parent later: the plugin's own recovery, the loss is told.
    loss.gained(5200);
    loss.lost(6000, "manager", kDriving);
    loss.parent(6800);
    loss.gained(6900);
    CHECK(loss.poll(7500, NULL, screen(kMenu), line, sizeof(line)));
    CHECK(strstr(line, "manager held 0.8 s;") && strstr(line, "; held again after 0.9 s"));

    loss = held();
    loss.released(8000);
    loss.lost(8100, "manager", kDriving);
    CHECK(!loss.poll(10000, NULL, screen(kMenu), line, sizeof(line)));
    loss.gained(20000);
    loss.lost(30000, "manager", kDriving); // long after the release
    CHECK(loss.poll(31500, NULL, screen(kMenu), line, sizeof(line)));

    loss = held();
    loss.forget();
    loss.lost(5000, "manager", kDriving); // focus already gone: nothing to lose
    CHECK(!loss.poll(7000, NULL, screen(kMenu), line, sizeof(line)));
    loss.gained(8000);
    loss.lost(9000, NULL, kDriving);
    loss.lost(9000, "", kDriving);
    CHECK(!loss.poll(11000, NULL, screen(kMenu), line, sizeof(line)));
}

// One line per 10 s; the next says how many were left out.
static void test_rate_limit(void) {
    FocusLoss loss = held();
    char line[256];
    loss.lost(5000, "manager", kDriving);
    CHECK(loss.poll(6500, NULL, screen(kMenu), line, sizeof(line)));
    loss.gained(7000);
    loss.lost(8000, "manager", kDriving);
    CHECK(!loss.poll(9500, NULL, screen(kMenu), line, sizeof(line)));
    loss.gained(10000);
    loss.lost(15000, "manager", kDriving);
    CHECK(!loss.poll(16400, NULL, screen(kMenu), line, sizeof(line)));
    CHECK(loss.poll(16500, NULL, screen(kMenu), line, sizeof(line)));
    CHECK(strstr(line, "manager held 5.0 s;"));
    CHECK(ends(line, "; 1 more not logged"));
}

// Short buffers are cut, never overrun; the line stays one line.
static void test_short_buffer(void) {
    char line[24];
    memset(line, 'x', sizeof(line));
    FocusLoss loss = held();
    loss.lost(5000, "manager", kDriving);
    CHECK(loss.poll(6500, NULL, screen(kMenu), line, 16));
    CHECK(!strcmp(line, "focus lost (una") && line[16] == 'x');
    loss = held();
    loss.lost(5000, "manager", kDriving);
    CHECK(!loss.poll(6500, NULL, screen(kMenu), line, 0));
}

int main(void) {
    test_screen_info();
    test_unasked();
    test_driver_key();
    test_car_and_unknowns();
    test_not_told();
    test_rate_limit();
    test_short_buffer();
    puts("focus loss tests passed");
    return 0;
}
