// SPDX-License-Identifier: MPL-2.0
// An application coming back after what took the screen passed (nbt/gui/app_return.hpp).
#include "nbt/gui/app_return.hpp"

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

using nbt::gui::AppReturn;
using nbt::gui::ReturnForCar;
using nbt::gui::ReturnForManager;
using nbt::gui::ReturnHeld;
using nbt::gui::ReturnNone;
using nbt::gui::ReturnShown;

static void test_call_status(void) {
    CHECK(nbt::gui::carCallActive("{\"callStatus\":{\"id\":0,\"state\":1}}"));
    CHECK(nbt::gui::carCallActive("{\"callStatus\":{\"id\":1,\"state\":4}}"));
    CHECK(!nbt::gui::carCallActive("{\"callStatus\":{\"id\":0,\"state\":0}}"));
    CHECK(!nbt::gui::carCallActive("{\"callStatus\":{\"id\":0}}"));
    CHECK(!nbt::gui::carCallActive("{\"callStatus\":{\"state\":x}}"));
    CHECK(!nbt::gui::carCallActive(NULL));
}

// Reverse gear: busy before iDrive took the screen; back 1 s after it passed.
static void test_reverse(void) {
    AppReturn r;
    r.reset();
    uint64_t t = 1000;
    CHECK(r.poll(t, true, false, false) == ReturnNone);
    r.left("gauges", ReturnShown, ReturnForCar, t + 200);
    for (t = 1250; t < 9000; t += 250) {
        CHECK(r.poll(t, true, false, false) == ReturnNone); // the camera stays
    }
    CHECK(r.poll(t, false, true, false) == ReturnNone); // the manager still closing
    CHECK(r.poll(t + 250, false, false, false) == ReturnNone);
    CHECK(r.poll(t + 1000, false, false, false) == ReturnShown);
    CHECK(!strcmp(r.app(), "gauges") && !r.pending());
    CHECK(r.poll(t + 2000, false, false, false) == ReturnNone); // once
}

// A call's state can come after iDrive's call screen took the screen.
static void test_call_after_the_screen(void) {
    AppReturn r;
    r.reset();
    r.left("android-auto", ReturnHeld, ReturnForCar, 10000);
    CHECK(r.poll(10250, false, false, false) == ReturnNone);
    CHECK(r.poll(11500, true, false, false) == ReturnNone); // the call, 1.5 s later
    CHECK(r.poll(70000, true, false, false) == ReturnNone);
    CHECK(r.poll(70250, false, false, false) == ReturnNone);
    CHECK(r.poll(71250, false, false, false) == ReturnHeld);
}

// NAV or MENU with no car event: the driver's choice, unless iDrive comes back.
static void test_driver_choice(void) {
    AppReturn r;
    r.reset();
    r.left("doom", ReturnShown, ReturnForCar, 20000);
    for (uint64_t t = 20250; t < 25000; t += 250) {
        CHECK(r.poll(t, false, false, false) == ReturnNone);
    }
    CHECK(r.poll(30000, true, false, false) == ReturnNone); // later reverse: not why it left
    CHECK(r.poll(31000, false, false, false) == ReturnNone);
    CHECK(r.poll(33000, false, false, false) == ReturnNone);
    CHECK(r.poll(41000, false, false, true) == ReturnShown); // iDrive back to the blank state
}

// iDrive back on the blank state at once, as after reverse in the car (0.35).
static void test_blank_by_itself(void) {
    AppReturn r;
    r.reset();
    r.poll(98860, true, false, false);
    r.left("doom", ReturnShown, ReturnForCar, 99458);
    CHECK(r.poll(99500, false, true, false) == ReturnNone); // the manager closing
    CHECK(r.poll(101076, false, false, true) == ReturnShown);
}

// The phone opened the manager over an application holding iDrive.
static void test_manager_over(void) {
    AppReturn r;
    r.reset();
    r.left("android-auto", ReturnHeld, ReturnForManager, 50000);
    CHECK(r.poll(50250, false, false, false) == ReturnNone); // not opened yet
    CHECK(r.poll(50500, false, true, false) == ReturnNone);
    CHECK(r.poll(80000, false, true, false) == ReturnNone);
    CHECK(r.poll(80250, true, false, false) == ReturnNone); // closed for the camera
    CHECK(r.poll(90000, false, false, false) == ReturnHeld);
}

static void test_expiry_and_cancel(void) {
    AppReturn r;
    r.reset();
    r.poll(1000, true, false, false);
    r.left("gauges", ReturnShown, ReturnForCar, 1000);
    CHECK(r.poll(1000 + nbt::gui::kReturnShownMs + 1, true, false, false) == ReturnNone);
    CHECK(!r.pending()); // paused that long, its host stops it
    r.left("android-auto", ReturnHeld, ReturnForCar, 200000);
    CHECK(r.poll(200000 + nbt::gui::kReturnShownMs + 1, true, false, false) == ReturnNone);
    CHECK(r.pending()); // not paused: it waits longer
    r.cancel();
    CHECK(r.poll(400000, false, false, true) == ReturnNone);
    r.left("", ReturnShown, ReturnForCar, 1);
    CHECK(!r.pending());
}

// The plugin stamps the aside inside a poll, after that poll read its clock: the
// same poll and the next ones wait for the GUI's note (car, 0.36.0: the stamp
// came 9 ms after the poll's clock, the wait ended at once and the note was
// never read; the application stayed paused).
static void test_note_wait(void) {
    using nbt::gui::kReturnNoteMs;
    using nbt::gui::returnNoteWaitOver;
    const uint64_t aside = 66909;
    CHECK(!returnNoteWaitOver(aside, 66900)); // the poll that sent the aside
    CHECK(!returnNoteWaitOver(aside, aside));
    CHECK(!returnNoteWaitOver(aside, 67900)); // the next poll reads the note
    CHECK(!returnNoteWaitOver(aside, aside + kReturnNoteMs));
    CHECK(returnNoteWaitOver(aside, aside + kReturnNoteMs + 1));
    CHECK(!returnNoteWaitOver(aside, 0)); // a clock read failed in the plugin: 0
}

static void test_late_camera(void) {
    AppReturn r;
    r.reset();
    r.left("gauges", ReturnShown, ReturnForCar, 10000);
    CHECK(r.poll(12501, true, false, false) == ReturnNone);
    CHECK(r.poll(15000, false, false, false) == ReturnNone);
    CHECK(r.poll(15999, false, false, false) == ReturnNone);
    CHECK(r.poll(16000, false, false, false) == ReturnShown);
    CHECK(!r.pending());
}

static void test_interruption_return(void) {
    AppReturn r;
    r.reset();
    r.left("gauges", ReturnShown, ReturnForCar, 10000);
    CHECK(r.poll(11000, false, false, false, 0, 9000) == ReturnNone);
    CHECK(r.poll(12000, true, false, false, 0, 12000) == ReturnNone);
    CHECK(r.poll(13000, false, true, false, 0, 12000) == ReturnNone);
    CHECK(r.poll(14000, false, false, false, 0, 12000) == ReturnShown);
    r.left("android-auto", ReturnHeld, ReturnForCar, 20000);
    CHECK(r.poll(24000, false, false, false, 0, 23500) == ReturnHeld);
    r.left("gauges", ReturnShown, ReturnForCar, 30000);
    CHECK(r.poll(31000, false, false, false, 29900) == ReturnNone);
    CHECK(r.poll(34000, true, false, false) == ReturnNone);
    CHECK(r.poll(35000, false, false, false) == ReturnNone);
    CHECK(r.poll(37000, false, false, false, 0, 36000) == ReturnNone);
    CHECK(r.poll(38000, false, false, true) == ReturnShown);
    r.left("gauges", ReturnShown, ReturnForCar, 40000);
    CHECK(r.poll(45000, true, false, false) == ReturnNone);
    CHECK(r.poll(46000, false, false, false) == ReturnNone);
    CHECK(r.poll(47000, false, false, false) == ReturnShown);
    r.left("gauges", ReturnShown, ReturnForCar, 60000);
    CHECK(r.poll(65001, true, false, false) == ReturnNone);
    CHECK(r.poll(66000, false, false, false) == ReturnNone);
    CHECK(r.poll(68000, false, false, false) == ReturnNone);
}

int main(void) {
    test_interruption_return();
    test_late_camera();
    test_call_status();
    test_note_wait();
    test_reverse();
    test_call_after_the_screen();
    test_driver_choice();
    test_blank_by_itself();
    test_manager_over();
    test_expiry_and_cancel();
    puts("app return tests passed");
    return 0;
}
