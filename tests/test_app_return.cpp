// SPDX-License-Identifier: MPL-2.0
// An application coming back after what took the screen passed (nbt/gui/app_return.hpp).
#include "../plugin/capture_diag.hpp"
#include "nbt/capture/classifier.h"
#include "nbt/gui/app_return.hpp"
#include "nbt/gui/left_over.hpp"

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
using nbt::gui::ReturnKind;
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

/* The keys the capture shim saw go to iDrive, as the plugin keeps them
 * (plugin/capture_diag.hpp) and passes them on (plugin.cpp). */
struct Keys {
    nbt::plugin::CaptureDiagLogState state;
    Keys() {
        memset(&state, 0, sizeof(state));
    }
    /* One status message at `ms`, classed as the shim does (BACK slot 1, OPTION slot 2). */
    void message(uint64_t ms, unsigned fblock, unsigned inst, unsigned fkt,
                 const unsigned char *data, unsigned size) {
        unsigned char bytes[64];
        memset(bytes, 0, sizeof(bytes));
        bytes[8] = 0x01;
        bytes[11] = 0x80;
        bytes[16 + 4] = 2;
        bytes[16 + 8] = 1;
        bytes[16 + 16] = static_cast<unsigned char>(fblock);
        bytes[16 + 17] = static_cast<unsigned char>(inst);
        bytes[16 + 18] = static_cast<unsigned char>(fkt);
        bytes[16 + 19] = static_cast<unsigned char>(fkt >> 8);
        bytes[16 + 20] = 0x0C;
        bytes[16 + 28] = static_cast<unsigned char>(size);
        memcpy(bytes + 48, data, size);
        nbt_capture_packet packet;
        CHECK(nbt_capture_classify_bytes(bytes, 48 + size, NULL, &packet) == 0 && packet.has_most);
        nbt_capture_diag_slot slot;
        memset(&slot, 0, sizeof(slot));
        slot.kind = NBT_CAPTURE_DIAG_NATIVE_KEY;
        slot.fblock = packet.fblock;
        slot.fkt = packet.fkt;
        slot.timestamp_ms = ms;
        slot.detail = nbt_capture_native_key(&packet, 1u << 1 | 1u << 2);
        nbt::plugin::captureDiagEvent(&slot, &state);
    }
    void push(uint64_t ms) { // the older controller's knob, down and up
        const unsigned char down[7] = {0, 0, 0, 1, 0, 0x1E, 1}, up[7] = {0, 0, 0, 0, 0, 0x1E, 1};
        message(ms, 0xE5, 0x01, 0x0C20, down, 7);
        message(ms + 100, 0xE5, 0x01, 0x0C20, up, 7);
    }
    void tilt(uint64_t ms) {
        const unsigned char down[7] = {0, 0, 0, 1, 4, 0x1D, 0}, up[7] = {0, 0, 0, 0, 0, 0x1D, 0};
        message(ms, 0xE5, 0x01, 0x0C20, down, 7);
        message(ms + 100, 0xE5, 0x01, 0x0C20, up, 7);
    }
    void hardKey(uint64_t ms, unsigned slot) { // the knob's: 0 MENU, 1 BACK, 2 OPTION, 5 NAV
        unsigned char keys[7] = {0, 0, 0, 0, 0, 0, 0};
        keys[slot] = 1;
        message(ms, 0xE5, 0x03, 0x0C47, keys, 7);
        keys[slot] = 0;
        message(ms + 100, 0xE5, 0x03, 0x0C47, keys, 7);
    }
    void favourite(uint64_t ms, unsigned char state3) { // number key 3: 1 touched, 2 pressed
        const unsigned char keys[8] = {0, 0, state3, 0, 0, 0, 0, 0};
        message(ms, 0x15, 0x0C, 0x0C02, keys, 8);
    }
    nbt::gui::ReturnKind poll(AppReturn &r, uint64_t now, bool busy, bool blank = false) {
        return r.poll(now, busy, false, blank, state.modeMs, 0, state.maybeMs);
    }
};

// Scenario A (0.55.0 to 0.57.1: it never came back): a call over an application,
// accepted and ended with a push on iDrive's call screen, BACK and OPTION there too.
static void test_call_handled_with_the_knob(void) {
    const ReturnKind kinds[] = {ReturnShown, ReturnHeld};
    for (unsigned i = 0; i < 2; ++i) {
        AppReturn r;
        r.reset();
        Keys keys;
        CHECK(keys.poll(r, 9000, false) == ReturnNone);
        r.left(i ? "android-auto" : "gauges", kinds[i], ReturnForCar, 10000);
        CHECK(keys.poll(r, 10500, true) == ReturnNone); // the call's state
        keys.push(12000);                               // accepted
        CHECK(keys.poll(r, 12500, true) == ReturnNone);
        keys.hardKey(15000, 1);
        keys.hardKey(15300, 2);
        keys.favourite(15600, 1); // a finger resting on a number key
        keys.favourite(15700, 0);
        CHECK(keys.poll(r, 16000, true) == ReturnNone);
        keys.push(19800); // ended
        CHECK(keys.poll(r, 20000, true) == ReturnNone);
        CHECK(keys.poll(r, 20500, false) == ReturnNone);
        CHECK(keys.state.keyMs == 19900 && !keys.state.modeMs && !keys.state.maybeMs);
        CHECK(keys.poll(r, 21600, false) == kinds[i]);
    }
}

// Scenario B: an application holding iDrive does not capture, so its own pushes
// reach iDrive. One a second before the call screen is no choice of the driver's.
static void test_push_just_before_a_call(void) {
    AppReturn r;
    r.reset();
    Keys keys;
    keys.push(9000);
    CHECK(keys.poll(r, 9200, false) == ReturnNone);
    r.left("android-auto", ReturnHeld, ReturnForCar, 10000);
    CHECK(keys.poll(r, 10500, true) == ReturnNone);
    CHECK(keys.poll(r, 20500, false) == ReturnNone);
    CHECK(keys.poll(r, 21600, false) == ReturnHeld);
}

// A camera view looked around with the knob's tilt and push.
static void test_camera_with_a_tilt(void) {
    AppReturn r;
    r.reset();
    Keys keys;
    CHECK(keys.poll(r, 1000, true) == ReturnNone);
    r.left("gauges", ReturnShown, ReturnForCar, 1200);
    keys.tilt(3000);
    keys.push(4000);
    CHECK(keys.poll(r, 4500, true) == ReturnNone);
    CHECK(keys.poll(r, 9000, false) == ReturnNone);
    CHECK(keys.poll(r, 10000, false) == ReturnShown);
}

// MENU or NAV during the call, or just before the application left: the driver
// went elsewhere, and the call or a camera after it brings nothing back.
static void test_menu_during_a_call(void) {
    for (unsigned slot = 0; slot < 6; slot += 5) {
        AppReturn r;
        r.reset();
        Keys keys;
        r.left("gauges", ReturnShown, ReturnForCar, 10000);
        CHECK(keys.poll(r, 10500, true) == ReturnNone);
        keys.push(12000);
        keys.hardKey(15000, slot);
        CHECK(keys.state.modeMs == 15000);
        CHECK(keys.poll(r, 15500, true) == ReturnNone);
        CHECK(keys.poll(r, 20500, false) == ReturnNone);
        CHECK(keys.poll(r, 21600, false) == ReturnNone && r.pending());
        CHECK(keys.poll(r, 30000, false, true) == ReturnShown); // iDrive itself comes back
    }
    AppReturn r;
    r.reset();
    Keys keys;
    keys.hardKey(9500, 0); // MENU took the screen, reverse 2 s later
    r.left("android-auto", ReturnHeld, ReturnForCar, 10000);
    CHECK(keys.poll(r, 12000, true) == ReturnNone);
    CHECK(keys.poll(r, 20000, false) == ReturnNone);
    CHECK(keys.poll(r, 21100, false) == ReturnNone && r.pending());
}

// A number key's favourite: a choice of the driver's when the car did not need
// the screen (the application left for it), none on the call screen. A key an
// older shim did not class is no choice either (as up to 0.54).
static void test_number_key(void) {
    AppReturn r;
    r.reset();
    Keys keys;
    keys.favourite(9000, 1);
    keys.favourite(9200, 2); // pressed: its favourite's screen takes the panel
    CHECK(keys.poll(r, 9500, false) == ReturnNone);
    r.left("gauges", ReturnShown, ReturnForCar, 10000);
    CHECK(keys.poll(r, 12000, true) == ReturnNone); // reverse 2 s later
    CHECK(keys.poll(r, 20000, false) == ReturnNone);
    CHECK(keys.poll(r, 21100, false) == ReturnNone && r.pending());
    r.reset();
    Keys call;
    r.left("gauges", ReturnShown, ReturnForCar, 10000);
    CHECK(call.poll(r, 10500, true) == ReturnNone);
    call.favourite(15000, 2); // a station, during the call
    CHECK(call.poll(r, 15500, true) == ReturnNone);
    call.favourite(20100, 2); // and as it ends: the poll before saw the call
    CHECK(call.poll(r, 20500, false) == ReturnNone);
    CHECK(call.state.maybeMs == 20100 && call.state.pressMs == 20100);
    CHECK(call.poll(r, 21600, false) == ReturnShown);
    r.reset();
    Keys old;
    nbt_capture_diag_slot slot;
    memset(&slot, 0, sizeof(slot));
    slot.kind = NBT_CAPTURE_DIAG_NATIVE_KEY;
    slot.timestamp_ms = 9900; // detail 0: NBT_CAPTURE_NATIVE_UNKNOWN
    nbt::plugin::captureDiagEvent(&slot, &old.state);
    r.left("gauges", ReturnShown, ReturnForCar, 10000);
    CHECK(old.state.keyMs == 9900 && !old.state.modeMs && !old.state.maybeMs);
    CHECK(old.poll(r, 10500, true) == ReturnNone);
    CHECK(old.poll(r, 20500, false) == ReturnNone);
    CHECK(old.poll(r, 21600, false) == ReturnShown);
}

/* Reverse late after the application left: iDrive comes back to the plugin's empty
 * state under the camera and is sent on from it (nbt/gui/left_over.hpp), so nothing of
 * it is left when the camera closes. The application came back only without that
 * sending on, 0.60.3 and 0.60.4 left it away. */
static void test_late_reverse_over_our_empty_screen(void) {
    for (unsigned parent = 0; parent < 2; ++parent) {
        AppReturn r;
        r.reset();
        nbt::gui::LeftOver leftOver = nbt::gui::LeftOver();
        r.left("android-auto", ReturnHeld, ReturnForCar, 10000);
        uint64_t parentMs = 0;
        unsigned sent = 0;
        ReturnKind back = ReturnNone;
        uint64_t backMs = 0;
        for (uint64_t t = 10250; t < 40000 && back == ReturnNone; t += 250) {
            const bool reverse = t >= 18000 && t < 30000; // 8 s after it left
            if (t == 20000) {
                leftOver.focus(parent ? nbt::gui::HoldParent : nbt::gui::HoldBlank, true);
                parentMs = parent ? t : 0;
            }
            if (leftOver.poll(t, false)) { // as the plugin's polls: this first
                ++sent;
                leftOver.focus(parent ? nbt::gui::HoldParent : nbt::gui::HoldBlank, false);
                parentMs = 0;
            }
            back = r.poll(t, reverse, false, leftOver.blank, 0, parentMs);
            backMs = t;
        }
        CHECK(sent == 1 && back == ReturnHeld && backMs == 31000); // 1 s after the camera
        // MENU after that: the driver's choice still wins.
        r.left("android-auto", ReturnHeld, ReturnForCar, 50000);
        CHECK(r.poll(58000, true, false, !parent, 0, parent ? 58000 : 0) == ReturnNone);
        CHECK(r.poll(62000, true, false, false, 61000) == ReturnNone);
        CHECK(r.poll(63000, false, false, false, 61000) == ReturnNone);
        CHECK(r.poll(65000, false, false, false, 61000) == ReturnNone);
    }
}

int main(void) {
    test_call_handled_with_the_knob();
    test_push_just_before_a_call();
    test_camera_with_a_tilt();
    test_menu_during_a_call();
    test_number_key();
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
    test_late_reverse_over_our_empty_screen();
    puts("app return tests passed");
    return 0;
}
