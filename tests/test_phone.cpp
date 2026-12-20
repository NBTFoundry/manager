// SPDX-License-Identifier: MPL-2.0
#include "nbt/core/text.hpp"
#include "nbt/crypto/ec_public_key.hpp"
#include "nbt/gui/phone_wake.hpp"
#include "nbt/platform/unit.hpp"
#include "nbt/util.h"
#include "nbt/worker/phone_auth.hpp"
#include "nbt/worker/phone_routes.hpp"
#include "nbt/worker/self_test.hpp"
#include "nbt/worker/worker.hpp"
#include "phone_vectors.hpp"
#include "support/check.hpp"
#include <fcntl.h>
#include <openssl/ec.h>
#include <openssl/ecdsa.h>
#include <openssl/obj_mac.h>
#include <openssl/sha.h>
#include <string.h>
#include <unistd.h>
using nbt::core::Span;
using nbt::crypto::EcPublicKey;
static bool run() {
    EC_KEY *key = EC_KEY_new_by_curve_name(NID_X9_62_prime256v1);
    TEST_CHECK(key && EC_KEY_generate_key(key) == 1);
    unsigned char pub[65], digest[32], changed[32], signature[72];
    unsigned sigSize = sizeof(signature);
    TEST_CHECK(EC_POINT_point2oct(EC_KEY_get0_group(key), EC_KEY_get0_public_key(key),
                                  POINT_CONVERSION_UNCOMPRESSED, pub, 65, NULL) == 65);
    TEST_CHECK(EcPublicKey::valid(pub));
    char id[65];
    TEST_CHECK(EcPublicKey::id(pub, id) && strlen(id) == 64);
    TEST_CHECK(SHA256(reinterpret_cast<const unsigned char *>("body"), 4, digest));
    TEST_CHECK(ECDSA_sign(0, digest, 32, signature, &sigSize, key) == 1);
    TEST_CHECK(EcPublicKey::verify(pub, Span<const uint8_t>(digest, 32),
                                   Span<const uint8_t>(signature, sigSize)));
    memcpy(changed, digest, 32);
    changed[0] ^= 1;
    TEST_CHECK(!EcPublicKey::verify(pub, Span<const uint8_t>(changed, 32),
                                    Span<const uint8_t>(signature, sigSize)));
    TEST_CHECK(!EcPublicKey::verify(pub, Span<const uint8_t>(digest, 31),
                                    Span<const uint8_t>(signature, sigSize)));
    pub[0] = 3;
    TEST_CHECK(!EcPublicKey::valid(pub));
    pub[0] = 4;
    EC_KEY_free(key);
    nbt::worker::PhoneNonces nonces;
    char nonce[65];
    TEST_CHECK(nonces.issue(10, nonce));
    TEST_CHECK(!nonces.take("bad", 11));
    TEST_CHECK(nonces.take(nonce, 11));
    TEST_CHECK(!nonces.take(nonce, 11));
    TEST_CHECK(nonces.issue(10, nonce));
    TEST_CHECK(!nonces.take(nonce, 60010));
    for (unsigned i = 0; i < 120; ++i) {
        TEST_CHECK(nonces.signatureAllowed(100));
    }
    TEST_CHECK(!nonces.signatureAllowed(100));
    TEST_CHECK(nonces.signatureAllowed(60100));
    nbt::worker::PhoneNonces full;
    for (unsigned i = 0; i < 32; ++i) {
        TEST_CHECK(full.issue(1, nonce));
    }
    TEST_CHECK(!full.issue(1, nonce));
    TEST_CHECK(full.issue(60001, nonce));
    TEST_CHECK(!full.issue(UINT64_MAX, nonce));
    char wifiNonce[65], usbNonce[65];
    nbt::worker::PhoneNonces scoped;
    TEST_CHECK(scoped.issue(1, wifiNonce) && scoped.issue(1, usbNonce, true));
    TEST_CHECK(!scoped.take(wifiNonce, 2, true));
    scoped.clearUsb();
    TEST_CHECK(scoped.take(wifiNonce, 2) && !scoped.take(usbNonce, 2, true));
    memset(nonce, '0', 64);
    nonce[64] = 0;
    unsigned char body[32];
    TEST_CHECK(SHA256(NULL, 0, body));
    TEST_CHECK(nbt::worker::phoneRequestDigest("GET", "/v1/apps", "172.16.222.1:8081", nonce, 0,
                                               body, digest));
    const char canonical[] = "NBT-REQ-1\nGET\n/v1/apps\n172.16.222.1:8081\n"
                             "0000000000000000000000000000000000000000000000000000000000000000\n0\n"
                             "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855\n";
    TEST_CHECK(
        SHA256(reinterpret_cast<const unsigned char *>(canonical), strlen(canonical), changed));
    TEST_CHECK(!memcmp(digest, changed, 32));
    TEST_CHECK(
        !nbt::worker::phoneRequestDigest("GET", "/v1/apps\n", "host", nonce, 0, body, digest));
    TEST_CHECK(
        !nbt::worker::phoneRequestDigest("DELETE", "/v1/apps", "host", nonce, 0, body, digest));
    unsigned char usbDigest[32], expectedUsb[32];
    TEST_CHECK(nbt::worker::phoneRequestDigest("GET", "/v1/apps",
                                               "usb:0123456789abcdef0123456789abcdef:worker", nonce,
                                               0, body, usbDigest, true));
    TEST_CHECK(nbt_hex_decode("59e1cdb9a7afb4acab4b209164d320ef3456fe839b1824f8c464bb1f8221b155",
                              expectedUsb, 32) == 0);
    TEST_CHECK(!memcmp(usbDigest, expectedUsb, 32));
    TEST_CHECK(nbt::worker::phoneRequestDigest(
        "GET", "/v1/apps", "usb:0123456789abcdef0123456789abcdef:worker", nonce, 0, body, digest));
    TEST_CHECK(memcmp(usbDigest, digest, 32));
    char code[7];
    TEST_CHECK(nbt::worker::phonePairingCode(nonce, pub, code) && strlen(code) == 6);
    TEST_CHECK(signingVectors());
    using namespace nbt::gui;
    TEST_CHECK(phoneWakeRule(false, true, 0, 100, true, true, 100, false, 100) == WakeOff);
    TEST_CHECK(phoneWakeRule(true, false, 0, 100, true, true, 100, false, 100) == WakeMoving);
    TEST_CHECK(phoneWakeRule(true, true, 1, 100, true, true, 100, false, 100) == WakeMoving);
    TEST_CHECK(phoneWakeRule(true, true, 0, 100, true, true, 100, false, 3101) == WakeMoving);
    TEST_CHECK(phoneWakeRule(true, true, 0, 100, false, true, 100, false, 100) == WakeBusy);
    TEST_CHECK(phoneWakeRule(true, true, 0, 100, true, false, 100, false, 100) == WakeBusy);
    TEST_CHECK(phoneWakeRule(true, true, 0, 100, true, true, 100, false, 100) == WakeOpening);
    TEST_CHECK(phoneWakeRule(true, true, 0, 100, false, false, 0, true, 100) == WakeOpen);
    unsigned speed = 7;
    TEST_CHECK(phoneSpeed("{\"speedActual\":0}", speed) && speed == 0);
    TEST_CHECK(!phoneSpeed("{\"speedActual\":-1}", speed));
    TEST_CHECK(!phoneSpeed("{\"speedActual\":00}", speed));
    TEST_CHECK(!phoneSpeed("{\"speedActual\":65536}", speed));
    TEST_CHECK(!phoneSpeed("{\"speedActual\":18446744073709551616}", speed));
    TEST_CHECK(phoneSpeed("{\"speedActual\":65535}", speed) && speed == 65535);
    unsigned gear = 9;
    TEST_CHECK(phoneCarValue("{\"gear\":2}", "gear", gear) && gear == 2);
    TEST_CHECK(phoneCarValue("{\"PDCStatus\":3}", "PDCStatus", gear) && gear == 3);
    TEST_CHECK(!phoneCarValue("{\"gear\":2}", "PDCStatus", gear));
    TEST_CHECK(!phoneCarValue("{\"gear\":-1}", "gear", gear));
    TEST_CHECK(!phoneCarValue("{\"gear\":2,\"x\":1}", "gear", gear));
    TEST_CHECK(phoneParking(2, -1) && phoneParking(-1, 1) && phoneParking(3, 1));
    /* The display probe: iDrive's 256 with hidden surfaces is alone; a shown
     * one (asked after) keeps the panel busy (car 0.17.1: Android Auto waiting
     * in the background kept 1281-1283 there, every wake heard busy). */
    int others[8];
    TEST_CHECK(phoneRenderOthers("layer 0x80000000\n    - surface render order: 256(0x100),\n",
                                 others, 8) == 0);
    TEST_CHECK(phoneRenderOthers("  - surface render order: 1283(0x503), 256(0x100), 1024(0x400),\n"
                                 "  - opacity: 1\n",
                                 others, 8) == 2 &&
               others[0] == 1283 && others[1] == 1024);
    TEST_CHECK(phoneRenderOthers("  - surface render order: 1290(0x50a),\n", others, 8) == -2);
    {
        // LayerManagerControl's answer: all of it and its end in one poll.
        int ends[2];
        TEST_CHECK(pipe(ends) == 0 && fcntl(ends[0], F_SETFL, O_NONBLOCK) == 0);
        char got[8];
        size_t used = 0;
        TEST_CHECK(phoneDrain(ends[0], got, sizeof(got), used) == 0 && used == 0);
        TEST_CHECK(write(ends[1], "abc", 3) == 3);
        TEST_CHECK(phoneDrain(ends[0], got, sizeof(got), used) == 0 && !strcmp(got, "abc"));
        TEST_CHECK(write(ends[1], "de", 2) == 2 && close(ends[1]) == 0);
        TEST_CHECK(phoneDrain(ends[0], got, sizeof(got), used) == 1 && !strcmp(got, "abcde"));
        close(ends[0]);
        TEST_CHECK(pipe(ends) == 0 && fcntl(ends[0], F_SETFL, O_NONBLOCK) == 0);
        TEST_CHECK(write(ends[1], "12345678", 8) == 8 && close(ends[1]) == 0);
        used = 0;
        TEST_CHECK(phoneDrain(ends[0], got, sizeof(got), used) == -1 && used == 7);
        close(ends[0]);
        used = 0;
        TEST_CHECK(phoneDrain(-1, got, sizeof(got), used) == -1);
    }
    TEST_CHECK(phoneRenderOthers("  - surface render order: 256(0x100), 1(0x1), 2(0x2)\n", others,
                                 1) == -1);
    TEST_CHECK(phoneRenderOthers("no such layer", others, 8) == -1);
    TEST_CHECK(
        phoneSurfaceHidden("surface 1283\n  - visibility:         0\n  - native surface: 5\n"));
    TEST_CHECK(!phoneSurfaceHidden("  - visibility:         1\n"));
    TEST_CHECK(!phoneSurfaceHidden("  - visibility:         10\n"));
    TEST_CHECK(!phoneSurfaceHidden("failed to get surface"));
    {
        // The original NBT's launcher --screen-check: free, busy with the window, else unknown.
        unsigned window = 7;
        TEST_CHECK(phoneScreenCheck("SCREEN free\n", &window) == 1 && window == 0);
        TEST_CHECK(phoneScreenCheck("SCREEN busy 0x41c\n", &window) == 0 && window == 0x41c);
        TEST_CHECK(phoneScreenCheck("SCREEN busy 0x0\n", &window) == 0 && window == 0);
        const char *const unknown[] = {"SCREEN unknown no log\n",
                                       "SCREEN free",
                                       "SCREEN busy 0x\n",
                                       "SCREEN busy 0x-1\n",
                                       "SCREEN busy 0x41c junk\n",
                                       "SCREEN busy 0x1ffffffff\n",
                                       "",
                                       NULL};
        for (size_t i = 0; i < sizeof(unknown) / sizeof(unknown[0]); ++i) {
            TEST_CHECK(phoneScreenCheck(unknown[i], &window) == -1 && window == 0);
        }
    }
    TEST_CHECK(!phoneParking(3, 3) && !phoneParking(-1, -1) && !phoneParking(4, 0));
    // A menu title in the car's language: read with '?' in place of the rest.
    const unsigned short title[] = {'M', 0xe9, 'd', 'i', 'a', 10, 0};
    char text[8];
    TEST_CHECK(phoneCarText(title, text, sizeof(text)) && !strcmp(text, "M?dia?"));
    TEST_CHECK(!phoneCarText(title, text, 6));
    TEST_CHECK(phoneCarText(title, text, 7) && !strcmp(text, "M?dia?"));
    TEST_CHECK(!phoneCarText(NULL, text, sizeof(text)));
    PhoneWake parsed;
    const char maxWake[] = "NBTWAKE1\nid=aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\n"
                           "when=18446744073709551615\nstate=4\n";
    TEST_CHECK(phoneWakeParse(maxWake, sizeof(maxWake) - 1, parsed));
    TEST_CHECK(parsed.when == UINT64_MAX && parsed.state == WakeOff);
    const char overflowWake[] = "NBTWAKE1\nid=aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\n"
                                "when=18446744073709551616\nstate=4\n";
    TEST_CHECK(!phoneWakeParse(overflowWake, sizeof(overflowWake) - 1, parsed));
    TEST_CHECK(!phoneWakeParse(maxWake, sizeof(maxWake), parsed));
    TEST_CHECK(!phoneWakeParse(maxWake, sizeof(maxWake) - 2, parsed));
    TEST_CHECK(!phoneContextSafe(
        "{\"graphicalContext\":{\"visibleContext\":692,\"widgetType\":\"Camera\"}}"));
    // Any screen of iDrive's but a camera view (0.15.0; before, home only).
    TEST_CHECK(
        !phoneContextSafe("{\"graphicalContext\":{\"visibleContext\":1023,\"focusIndex\":0}}"));
    TEST_CHECK(!phoneContextSafe("{\"graphicalContext\":{\"visibleContext\":692}}"));
    TEST_CHECK(!phoneContextSafe("{\"graphicalContext\":{\"visibleContext\":1013}}"));
    // Every screen without a focused widget reports GFXIDENTIFIER_INVALID (car
    // 0.15.0: 1171 and Media/Radio refused the phone).
    TEST_CHECK(phoneContextSafe("{\"graphicalContext\":{\"visibleContext\":1171,"
                                "\"widgetType\":\"GFXIDENTIFIER_INVALID\",\"menuTitle\":\"\"}}"));
    TEST_CHECK(!phoneContextSafe("{\"graphicalContext\":{\"visibleContext\":40,"
                                 "\"widgetType\":\"TopViewCamera\"}}"));
    TEST_CHECK(!phoneContextSafe("{\"graphicalContext\":{\"visibleContext\":-1}}"));
    TEST_CHECK(!phoneContextSafe("{\"graphicalContext\":{\"visibleContext\":}}"));
    TEST_CHECK(!phoneContextSafe("{\"graphicalContext\":{\"visibleContext\":12x}}"));
    TEST_CHECK(!phoneContextSafe("{\"speedActual\":0}"));
    TEST_CHECK(phoneContextSafe("{\"graphicalContext\":{\"visibleContext\":17,\"focusIndex\":2,"
                                "\"listIndex\":4,\"widgetType\":\"LT_List\"}}"));
    int context = 0;
    TEST_CHECK(phoneContextRead("{\"graphicalContext\":{\"visibleContext\":692}}", context) &&
               context == 692);
    TEST_CHECK(
        !phoneContextRead("{\"graphicalContext\":{\"visibleContext\":2147483648}}", context));
    TEST_CHECK(phoneContextSafe(
        "{\"graphicalContext\":{\"visibleContext\":3,\"focusIndex\":0,\"listIndex\":-1,"
        "\"widgetType\":\"LT_Table_ID6L_Pad_Title\",\"enabled\":\"1\"}}"));
    char path[] = "/tmp/nbt-phone-wake-XXXXXX";
    int fd = mkstemp(path);
    TEST_CHECK(fd >= 0);
    close(fd);
    PhoneWake wake = {{}, 123, WakeOpening}, readWake;
    memset(wake.id, 'a', 32);
    wake.id[32] = 0;
    TEST_CHECK(phoneWakeWrite(path, wake) && phoneWakeRead(path, readWake));
    TEST_CHECK(readWake.when == 123 && !strcmp(readWake.id, wake.id));
    unlink(path);
    TEST_CHECK(phoneDoorClaim(path) && phoneDoorClaim(path) && phoneDoorClaim(path) &&
               !phoneDoorClaim(path));
    // A start refused only because the manager was busy is given back.
    TEST_CHECK(phoneDoorGiveBack(path) && phoneDoorClaim(path) && !phoneDoorClaim(path));
    TEST_CHECK(phoneDoorReset(path) && !phoneDoorGiveBack(path) && phoneDoorClaim(path));
    unlink(path);
    // Automatic starts: asked for once per boot (the record outlives an iDrive restart).
    TEST_CHECK(bootOnceClaim(path) && !bootOnceClaim(path) && !bootOnceClaim(path));
    unlink(path);
    TEST_CHECK(symlink("/dev/null", path) == 0 && !bootOnceClaim(path));
    unlink(path);
    // The self test from a paired phone (PROTOCOL.md): asked of the open
    // manager through a mark its screen takes; one at a time.
    using namespace nbt::worker;
    WorkerState state;
    char out[160];
    const char kIdle[] = "0\ntitle\tNBT Manager\ntoggle\tselftest\tSelf test running\t0\n"
                         "button\tselftest-start\tStart the self test\n";
    TEST_CHECK(selfTestPagePhone(state, 1000, out, sizeof(out)) == 200 && !strcmp(out, kIdle));
    TEST_CHECK(selfTestStartPhone(state, true, 1000, out, sizeof(out), path) == 409 &&
               !strcmp(out, "ERR manager-closed\n") && !flagRecordTake(path));
    TEST_CHECK(selfTestStartPhone(state, false, 1000, out, sizeof(out), path) == 200 &&
               !strcmp(out, "OK\n"));
    TEST_CHECK(flagRecordTake(path) && !flagRecordTake(path));
    state.selfTestRun = 3; // SELFTEST PREPARE, from the screen
    state.selfTestSinceMs = 2000;
    TEST_CHECK(selfTestPagePhone(state, 3000, out, sizeof(out)) == 200 && !strncmp(out, "7\n", 2) &&
               strstr(out, "\tSelf test running\t1\n"));
    TEST_CHECK(selfTestStartPhone(state, false, 3000, out, sizeof(out), path) == 409 &&
               !strcmp(out, "ERR busy\n") && !flagRecordTake(path));
    TEST_CHECK(selfTestPagePhone(state, 2000 + 10 * 60 * 1000, out, sizeof(out)) == 200 &&
               !strncmp(out, "6\n", 2)); // a run that never reported is given up
    TEST_CHECK(selfTestPagePhone(state, 3000, out, 16) == 500);
    unlink(path);
    return true;
}
// GET /v1/manager: Evo's four fields as released phones read them; the platform after them on
// any other unit (PROTOCOL.md "Manager updates from a phone").
static bool managerLine() {
    using nbt::platform::selectUnit;
    char out[96];
    const char *formats = "NBTRLS1,NBTMGR1";
    TEST_CHECK(nbt::worker::phoneManagerLine("0.48.0", 12, formats, Span<char>(out, sizeof(out))) ==
                   200 &&
               !strcmp(out, "MANAGER\t0.48.0\t12\tNBTRLS1,NBTMGR1\n"));
    selectUnit(nbt::platform::kOriginalNbt);
    TEST_CHECK(nbt::worker::phoneManagerLine("0.48.0", 12, formats, Span<char>(out, sizeof(out))) ==
                   200 &&
               !strcmp(out, "MANAGER\t0.48.0\t12\tNBTRLS1,NBTMGR1\tqnx6.5-x86\n"));
    TEST_CHECK(nbt::worker::phoneManagerLine("0.48.0", 12, formats, Span<char>(out, 37)) == 500);
    selectUnit(nbt::platform::kEvo);
    TEST_CHECK(nbt::worker::phoneManagerLine("0.48.0", 12, formats, Span<char>(out, 26)) == 500);
    return true;
}
int main() {
    TEST_RUN(run);
    TEST_RUN(managerLine);
    return 0;
}
