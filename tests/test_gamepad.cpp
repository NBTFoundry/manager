// SPDX-License-Identifier: MPL-2.0
#include "nbt/bridge.h"
#include "nbt/gamepad/input.hpp"
#include "nbt/gamepad/relay.hpp"
#include "nbt/gamepad/reports.hpp"
#include "nbt/gamepad/service.hpp"
#include "nbt/gamepad/shared_state.hpp"
#include "nbt/gui/gamepad_input.hpp"
#include "nbt/platform/unit.hpp"
#include "nbt/util.h"
#include <assert.h>
#include <fcntl.h>
#include <new>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
using namespace nbt::gamepad;
static void wire() {
    nbt_gamepad_wire_state state = {}, decoded = {};
    state.connected = 1;
    state.sequence = UINT32_MAX;
    state.buttons = NBT_GAMEPAD_BUTTONS;
    state.lx = -32768;
    state.ly = 32767;
    state.rt = 65535;
    uint8_t bytes[25];
    assert(nbt_gamepad_wire_encode(&state, bytes, sizeof(bytes)) == 24);
    assert(!nbt_gamepad_wire_decode(bytes, 24, &decoded));
    assert(decoded.lx == -32768 && decoded.ly == 32767 && decoded.rt == 65535);
    for (unsigned n = 0; n < 24; ++n) {
        assert(nbt_gamepad_wire_decode(bytes, n, &decoded));
    }
    assert(nbt_gamepad_wire_decode(bytes, 25, &decoded));
    for (unsigned i = 0; i < 3; ++i) {
        uint8_t saved = bytes[i];
        bytes[i] = i == 1 ? NBT_GAMEPAD_PADS + 1 : 2;
        assert(nbt_gamepad_wire_decode(bytes, 24, &decoded));
        bytes[i] = saved;
    }
    // Byte 1 numbers the pad (bridge 1.23): 1 or 2, never 0.
    assert(!nbt_gamepad_wire_decode(bytes, 24, &decoded) && decoded.pad == 0);
    bytes[1] = 2;
    assert(!nbt_gamepad_wire_decode(bytes, 24, &decoded) && decoded.pad == 1);
    bytes[1] = 0;
    assert(nbt_gamepad_wire_decode(bytes, 24, &decoded));
    bytes[1] = 1;
    state.pad = 1;
    assert(nbt_gamepad_wire_encode(&state, bytes, 24) == 24 && bytes[1] == 2);
    state.pad = NBT_GAMEPAD_PADS;
    assert(nbt_gamepad_wire_encode(&state, bytes, 24) < 0);
    state.pad = 0;
    assert(nbt_gamepad_wire_encode(&state, bytes, 24) == 24 && bytes[1] == 1);
    // Byte 3 is the family (bridge 1.5): 0-3 while connected, else rejected.
    assert(!decoded.family);
    for (unsigned family = 1; family <= NBT_GAMEPAD_FAMILY_MAX; ++family) {
        bytes[3] = static_cast<uint8_t>(family);
        assert(!nbt_gamepad_wire_decode(bytes, 24, &decoded) && decoded.family == family);
    }
    bytes[3] = NBT_GAMEPAD_FAMILY_MAX + 1;
    assert(nbt_gamepad_wire_decode(bytes, 24, &decoded));
    state.family = NBT_GAMEPAD_FAMILY_DUALSENSE;
    assert(nbt_gamepad_wire_encode(&state, bytes, 24) == 24 && bytes[3] == 3);
    state.family = NBT_GAMEPAD_FAMILY_MAX + 1;
    assert(nbt_gamepad_wire_encode(&state, bytes, 24) < 0);
    nbt_gamepad_wire_state none = {};
    none.family = NBT_GAMEPAD_FAMILY_XBOX; // a disconnected pad has no family
    assert(nbt_gamepad_wire_encode(&none, bytes, 24) < 0);
    state.family = 0;
    state.connected = 0;
    assert(nbt_gamepad_wire_encode(&state, bytes, 24) < 0);
    assert(nbt_gamepad_axis(-32768, 6553) == -32767);
    assert(nbt_gamepad_axis(32767, 6553) == 32767);
    assert(!nbt_gamepad_axis(-6553, 6553) && !nbt_gamepad_axis(6553, 6553));
    assert(nbt_gamepad_axis(6554, 6553) > 0 && !nbt_gamepad_axis(100, 32767));
}
static void reports() {
    assert(identify(0x045e, 0x02d1, 255, 0x47, 0xd0) == Gip);
    assert(identify(0x045e, 0x02ea, 255, 0x47, 0xd0) == Gip);
    assert(identify(0x045e, 0x0b12, 255, 0x47, 0xd0) == Gip);
    assert(identify(0x0e6f, 0x0165, 255, 0x47, 0xd0) == Gip);
    assert(identify(0x054c, 0x05c4, 3, 0, 0) == DualShock4);
    assert(identify(0x054c, 0x09cc, 3, 0, 0) == DualShock4);
    assert(identify(0x054c, 0x0ce6, 3, 0, 0) == DualSense);
    assert(identify(0x054c, 0x0df2, 3, 0, 0) == DualSense);
    assert(identify(0x054c, 0x0ba0, 3, 0, 0) == Unsupported);
    assert(identify(0x054c, 0x0ce6, 1, 0, 0) == Unsupported);
    for (unsigned f = DualShock4; f <= DualSense; ++f) {
        uint8_t p[64] = {1, 128, 128, 128, 128};
        const size_t b = f == DualShock4 ? 5 : 8, t = f == DualShock4 ? 8 : 5;
        p[b] = 8;
        p[t] = 255;
        nbt_gamepad_wire_state s = {};
        assert(decodeSony(static_cast<Family>(f), p, 64, s) == 1);
        assert(!s.buttons && !s.lx && !s.ly && s.lt == 65535);
        for (unsigned hat = 0; hat < 8; ++hat) {
            p[b] = static_cast<uint8_t>(hat | 32);
            assert(decodeSony(static_cast<Family>(f), p, 64, s) == 1);
            assert(s.buttons & NBT_GAMEPAD_SOUTH);
        }
        p[b] = 9;
        s.buttons = 123;
        assert(decodeSony(static_cast<Family>(f), p, 64, s) < 0 && s.buttons == 123);
        for (unsigned n = 0; n < 64; ++n) {
            assert(decodeSony(static_cast<Family>(f), p, n, s) < 0);
        }
    }
    GipSession gip;
    gip.reset(0x045e, 0x02ea);
    uint8_t out[64];
    unsigned count = 0;
    while (gip.output(out)) {
        ++count;
    }
    assert(count == 4);
    nbt_gamepad_wire_state s = {};
    uint8_t p[18] = {0x20, 0, 1, 14, 0x10, 0x10, 0xff, 3, 0xff, 3, 0, 0x80};
    assert(gip.feed(p, 18, s) == 1 && s.lx == -32768 && s.lt == 65535);
    assert(s.buttons == (NBT_GAMEPAD_SOUTH | NBT_GAMEPAD_LB));
    for (unsigned n = 0; n < 18; ++n) {
        assert(gip.feed(p, n, s) < 0);
    }
    p[7] = 4;
    assert(gip.feed(p, 18, s) < 0);
    p[7] = 3;
    const uint8_t guide[] = {7, 0x30, 0xab, 2, 1, 0x5b};
    assert(gip.feed(guide, sizeof(guide), s) == 1 && (s.buttons & NBT_GAMEPAD_GUIDE));
    assert(gip.output(out) == 13 && out[0] == 1 && out[2] == 0xab && out[5] == 7);
    uint8_t arrival[32] = {2, 0x30, 9, 28};
    assert(gip.feed(arrival, sizeof(arrival), s) == 1 && !s.connected && !s.buttons);
    assert(gip.output(out) == 13 && out[2] == 9);
    gip.reset(0x24c6, 0x543a);
    count = 0;
    while (gip.output(out)) {
        ++count;
    }
    assert(count == 5);
    for (unsigned i = 0; i < 40; ++i) {
        (void)gip.feed(guide, sizeof(guide), s);
    }
    count = 0;
    while (gip.output(out)) {
        ++count;
    }
    assert(count == 16);
}
static void input() {
    nbt_gamepad_wire_state s = {};
    s.connected = 1;
    s.sequence = UINT32_MAX;
    uint8_t p[24];
    Input in;
    s.buttons = NBT_GAMEPAD_SOUTH;
    s.family = NBT_GAMEPAD_FAMILY_DUALSHOCK4;
    assert(nbt_gamepad_wire_encode(&s, p, 24) > 0 && in.feed(p, 24, 100));
    assert(!in.state().buttons);                                // held across focus acquisition
    assert(in.state().family == NBT_GAMEPAD_FAMILY_DUALSHOCK4); // known before it is armed
    s.buttons = 0;
    s.sequence = 0;
    (void)nbt_gamepad_wire_encode(&s, p, 24);
    assert(in.feed(p, 24, 101));
    s.buttons = NBT_GAMEPAD_SOUTH;
    s.sequence = 1;
    (void)nbt_gamepad_wire_encode(&s, p, 24);
    assert(in.feed(p, 24, 102));
    assert(in.state().buttons == NBT_GAMEPAD_SOUTH && !in.feed(p, 24, 103));
    Navigation nav;
    s.buttons = NBT_GAMEPAD_UP;
    assert(nav.update(s, 0).pressed == NBT_GAMEPAD_UP);
    assert(!nav.update(s, 399).repeated);
    assert(nav.update(s, 400).repeated == NBT_GAMEPAD_UP);
    assert(!nav.update(s, 499).repeated);
    assert(nav.update(s, 500).repeated == NBT_GAMEPAD_UP);
    int a = -1, b = -1;
    assert(Service::socket(a, b));
    assert(send(a, p, 24, 0) == 24);
    in.poll(b, 603);
    assert(!in.state().connected);
    // Two pads on one descriptor (bridge 1.23): each state to its own reader.
    const auto put = [&](uint8_t pad, uint32_t buttons, int16_t lx, uint32_t sequence) {
        nbt_gamepad_wire_state t = {};
        t.connected = 1;
        t.pad = pad;
        t.buttons = buttons;
        t.lx = lx;
        t.sequence = sequence;
        t.family = pad ? NBT_GAMEPAD_FAMILY_XBOX : NBT_GAMEPAD_FAMILY_DUALSHOCK4;
        uint8_t q[24];
        assert(nbt_gamepad_wire_encode(&t, q, 24) == 24 && send(a, q, 24, 0) == 24);
    };
    Pads pads;
    put(0, 0, 0, 10);
    put(1, 0, 0, 10);
    put(0, NBT_GAMEPAD_SOUTH, 0, 11);
    put(1, NBT_GAMEPAD_EAST, -20000, 11); // the sequences are each pad's own
    unsigned delivered[2] = {0, 0};
    const auto count = [](void *c, const nbt_gamepad_wire_state &t) {
        ++static_cast<unsigned *>(c)[t.pad];
    };
    pads.poll(b, 700, count, delivered);
    assert(delivered[0] == 2 && delivered[1] == 2);
    assert(pads.state(0).buttons == NBT_GAMEPAD_SOUTH && pads.state(0).pad == 0);
    assert(pads.state(1).buttons == NBT_GAMEPAD_EAST && pads.state(1).pad == 1);
    assert(pads.state(0).family == NBT_GAMEPAD_FAMILY_DUALSHOCK4 &&
           pads.state(1).family == NBT_GAMEPAD_FAMILY_XBOX); // mixed pads
    assert(!pads.state(NBT_GAMEPAD_PADS).connected);
    // For menus, one pad of both: any button, the stick pushed furthest.
    nbt_gamepad_wire_state m = pads.merged();
    assert(m.connected && m.buttons == (NBT_GAMEPAD_SOUTH | NBT_GAMEPAD_EAST) && m.lx == -20000);
    assert(m.family == NBT_GAMEPAD_FAMILY_DUALSHOCK4);
    // The first pad's reader passes the second pad's states over.
    Input first;
    put(1, 0, 0, 12);
    first.poll(b, 710);
    assert(!first.state().connected);
    // A malformed datagram resets both.
    const uint8_t junk[24] = {1, 9};
    assert(send(a, junk, 24, 0) == 24);
    pads.poll(b, 720);
    assert(!pads.state(0).connected && !pads.state(1).connected && !pads.merged().connected);
    // Silence: each pad lets go after 500 ms on its own.
    put(0, 0, 0, 20);
    put(1, 0, 0, 20);
    pads.poll(b, 800);
    put(1, 0, 0, 21);
    pads.poll(b, 1200);
    pads.poll(b, 1301);
    assert(!pads.state(0).connected && pads.state(1).connected);
    close(a);
    close(b);
}
/* io-usb refusing the connection, as the car might. */
class RefusedUsb : public UsbTransport {
public:
    bool start() override {
        return false;
    }
    void stop() override {
    }
    int poll(unsigned, uint8_t *, size_t &) override {
        return -1;
    }
    bool write(unsigned, const uint8_t *, size_t) override {
        return false;
    }
    void close(unsigned) override {
    }
    Family family(unsigned) const override {
        return Unsupported;
    }
    unsigned vendor(unsigned) const override {
        return 0;
    }
    unsigned product(unsigned) const override {
        return 0;
    }
    UsbProblem problem() const override {
        const UsbProblem refused = {19, 0, 0, NULL};
        return refused;
    }
};
/* Two pads, each slot of its own family (mixed pads), unplugged one by one. */
class SimulatedUsb : public UsbTransport {
public:
    explicit SimulatedUsb(Family first = DualShock4, Family second = DualShock4) : running_(false) {
        families_[0] = first;
        families_[1] = second;
    }
    bool start() override {
        running_ = true;
        return true;
    }
    void stop() override {
        running_ = false;
    }
    int poll(unsigned slot, uint8_t p[64], size_t &n) override {
        if (!running_ || slot >= 2) {
            return -1;
        }
        if (isUnplugged(slot)) {
            const bool was = families_[slot] != Unsupported;
            families_[slot] = Unsupported;
            return was ? -1 : 0;
        }
        if (families_[slot] == Unsupported) {
            return 0;
        }
        memset(p, 0, 64);
        p[0] = 1;
        p[1] = p[2] = p[3] = p[4] = 128;
        p[families_[slot] == DualSense ? 8 : 5] = 8; // the D-pad at rest
        n = 64;
        return 1;
    }
    bool write(unsigned slot, const uint8_t *p, size_t n) override {
        if (slot < 2 && n <= sizeof(written[0])) {
            memcpy(written[slot], p, n);
            writtenSize[slot] = n;
            ++writes[slot];
        }
        return true;
    }
    void close(unsigned) override {
    }
    Family family(unsigned slot) const override {
        return slot < 2 ? families_[slot] : Unsupported;
    }
    unsigned vendor(unsigned slot) const override {
        return family(slot) != Unsupported ? 0x054c : 0;
    }
    unsigned product(unsigned slot) const override {
        return family(slot) == DualSense ? 0x0ce6 : family(slot) == DualShock4 ? 0x09cc : 0;
    }
    static void reset() {
        memset(written, 0, sizeof(written));
        memset(writtenSize, 0, sizeof(writtenSize));
        memset(writes, 0, sizeof(writes));
        unplug(0, false);
        unplug(1, false);
    }
    /* From the test's thread while the service polls on its own. */
    static void unplug(unsigned slot, bool gone) {
        assert(!pthread_mutex_lock(&lock));
        unplugged[slot] = gone;
        assert(!pthread_mutex_unlock(&lock));
    }
    static bool isUnplugged(unsigned slot) {
        assert(!pthread_mutex_lock(&lock));
        const bool gone = unplugged[slot];
        assert(!pthread_mutex_unlock(&lock));
        return gone;
    }
    static uint8_t written[2][64];
    static size_t writtenSize[2];
    static unsigned writes[2];
    static pthread_mutex_t lock;
    static bool unplugged[2];

private:
    bool running_;
    Family families_[2];
};
uint8_t SimulatedUsb::written[2][64];
size_t SimulatedUsb::writtenSize[2];
unsigned SimulatedUsb::writes[2];
pthread_mutex_t SimulatedUsb::lock = PTHREAD_MUTEX_INITIALIZER;
bool SimulatedUsb::unplugged[2];
/* Polls `pads` until `done` holds, at most a second. */
template <typename Done> static bool until(Pads &pads, int fd, Done done) {
    for (unsigned i = 0; i < 200; ++i) {
        uint64_t now = 0;
        assert(!nbt_monotonic_ms(&now));
        pads.poll(fd, now);
        if (done()) {
            return true;
        }
        usleep(5000);
    }
    return false;
}
static void service() {
    char root[] = "/tmp/nbt-gamepad-XXXXXX", path[256], error[128];
    assert(mkdtemp(root));
    snprintf(path, sizeof(path), "%s/state", root);
    assert(!mkdir(path, 0700));
    snprintf(path, sizeof(path), "%s/state/manager", root);
    assert(!mkdir(path, 0700));
    nbt_fs fs;
    assert(!nbt_fs_init(&fs, root, error, sizeof(error)));
    int a = -1, b = -1;
    assert(Service::socket(a, b));
    char shared[256];
    snprintf(shared, sizeof(shared), "%s/state/manager/pad-state", root);
    Service svc;
    assert(svc.start(&fs, a, std::unique_ptr<UsbTransport>(new (std::nothrow) SimulatedUsb()),
                     shared));
    Pads in;
    assert(until(in, b, [&]() { return in.state(0).connected && in.state(1).connected; }));
    assert(in.state(1).pad == 1 && in.state(1).family == NBT_GAMEPAD_FAMILY_DUALSHOCK4);
    // The Status page's report: the open pads, held by this service.
    Service::Report report = svc.report();
    assert(report.running && report.owner && !report.lockRefused);
    for (unsigned pad = 0; pad < 2; ++pad) {
        assert(report.pads[pad].family == DualShock4 && report.pads[pad].vendor == 0x054c &&
               report.pads[pad].product == 0x09cc);
    }
    assert(!report.problem.connectError && !report.problem.step);
    // io-usb refusing the connection shows its error. (Record locks do not
    // conflict within one process: the lock held by another process is
    // test_gamepad.py's.)
    {
        int c = -1, d = -1;
        assert(Service::socket(c, d));
        Service other;
        assert(other.start(&fs, c, std::unique_ptr<UsbTransport>(new (std::nothrow) RefusedUsb()),
                           NULL));
        for (unsigned i = 0; i < 200 && !other.report().problem.connectError; ++i) {
            usleep(5000);
        }
        report = other.report();
        assert(report.running && !report.owner && !report.lockRefused);
        assert(report.pads[0].family == Unsupported && report.problem.connectError == 19);
        other.stop();
        assert(!other.report().running);
        close(d);
    }
    // A DualShock 4 gets its light bar set once (report 0x05, 32 bytes), as
    // on a PS4: the first pad blue, the second red.
    for (unsigned pad = 0; pad < 2; ++pad) {
        const uint8_t *w = SimulatedUsb::written[pad];
        assert(SimulatedUsb::writes[pad] == 1 && SimulatedUsb::writtenSize[pad] == 32);
        assert(w[0] == 0x05 && w[1] == 0x07 && !w[7]);
        assert(pad ? (w[6] && !w[8]) : (!w[6] && w[8]));
    }
    // The same states are published for the application hosts, one record
    // each, and go stale once the GUI stops.
    StateReader shared_reader;
    uint64_t now = 0;
    assert(!nbt_monotonic_ms(&now) && shared_reader.read(shared, 0, now).connected);
    nbt_gamepad_wire_state second = shared_reader.read(shared, 1, now);
    assert(second.connected && second.pad == 1 && second.family == NBT_GAMEPAD_FAMILY_DUALSHOCK4);
    // The first pad unplugged: the second stays open, with its number.
    SimulatedUsb::unplug(0, true);
    assert(until(in, b, [&]() { return !in.state(0).connected; }));
    assert(in.state(1).connected);
    for (unsigned i = 0; i < 200 && svc.report().pads[0].family != Unsupported; ++i) {
        usleep(5000);
    }
    report = svc.report();
    assert(report.pads[0].family == Unsupported && report.pads[1].family == DualShock4);
    assert(!nbt_monotonic_ms(&now) && !shared_reader.read(shared, 0, now).connected &&
           shared_reader.read(shared, 1, now).connected);
    svc.stop();
    close(b);
    assert(!svc.report().running && svc.report().pads[1].family == Unsupported);
    assert(!shared_reader.read(shared, 0, now + kStateStaleMs + 1).connected);
    assert(!shared_reader.read(shared, 1, now + kStateStaleMs + 1).connected);
    // Mixed pads: each slot decoded by its own family; a DualShock 4 second
    // is red whatever the first is.
    {
        SimulatedUsb::reset();
        int c = -1, d = -1;
        assert(Service::socket(c, d));
        Service mixed;
        assert(mixed.start(
            &fs, c,
            std::unique_ptr<UsbTransport>(new (std::nothrow) SimulatedUsb(DualSense, DualShock4)),
            NULL));
        Pads pads;
        assert(
            until(pads, d, [&]() { return pads.state(0).connected && pads.state(1).connected; }));
        assert(pads.state(0).family == NBT_GAMEPAD_FAMILY_DUALSENSE &&
               pads.state(1).family == NBT_GAMEPAD_FAMILY_DUALSHOCK4);
        assert(!pads.state(0).buttons && !pads.state(1).buttons); // both D-pads at rest
        assert(!SimulatedUsb::writes[0] && SimulatedUsb::writes[1] == 1 &&
               SimulatedUsb::written[1][6] && !SimulatedUsb::written[1][8]);
        mixed.stop();
        close(d);
    }
    assert(!unlink(shared));
    snprintf(path, sizeof(path), "%s/state/manager/gamepad.lock", root);
    assert(!unlink(path));
    snprintf(path, sizeof(path), "%s/state/manager", root);
    assert(!rmdir(path));
    snprintf(path, sizeof(path), "%s/state", root);
    assert(!rmdir(path));
    assert(!rmdir(root));
}
class BlockingUsb : public UsbTransport {
public:
    BlockingUsb(int enteredFd, int unblockFd)
        : enteredFd_(enteredFd), unblockFd_(unblockFd), entered_(false) {
    }
    bool start() override {
        return true;
    }
    void stop() override {
    }
    int poll(unsigned, uint8_t[64], size_t &) override {
        if (!entered_) {
            entered_ = true;
            const char byte = 'e';
            if (::write(enteredFd_, &byte, 1) != 1) {
                return -1;
            }
        }
        struct pollfd pfd = {unblockFd_, POLLIN, 0};
        (void)::poll(&pfd, 1, 5000);
        return -1;
    }
    bool write(unsigned, const uint8_t *, size_t) override {
        return true;
    }
    void close(unsigned) override {
    }
    Family family(unsigned) const override {
        return DualShock4;
    }
    unsigned vendor(unsigned) const override {
        return 0x054c;
    }
    unsigned product(unsigned) const override {
        return 0x09cc;
    }

private:
    int enteredFd_;
    int unblockFd_;
    bool entered_;
};
static void boundedStop() {
    char root[] = "/tmp/nbt-gamepad-stop-XXXXXX", path[256], error[128];
    assert(mkdtemp(root));
    snprintf(path, sizeof(path), "%s/state", root);
    assert(!mkdir(path, 0700));
    snprintf(path, sizeof(path), "%s/state/manager", root);
    assert(!mkdir(path, 0700));
    nbt_fs fs;
    assert(!nbt_fs_init(&fs, root, error, sizeof(error)));
    int enteredPipe[2] = {-1, -1}, unblockPipe[2] = {-1, -1};
    assert(!pipe(enteredPipe) && !pipe(unblockPipe));
    int a = -1, b = -1;
    assert(Service::socket(a, b));
    Service svc;
    assert(svc.start(&fs, a,
                     std::unique_ptr<UsbTransport>(new (std::nothrow)
                                                       BlockingUsb(enteredPipe[1], unblockPipe[0])),
                     NULL));
    char marker = 0;
    assert(read(enteredPipe[0], &marker, 1) == 1 && marker == 'e');
    uint64_t startMs = 0, endMs = 0;
    assert(!nbt_monotonic_ms(&startMs));
    assert(!svc.stop(100));
    assert(!nbt_monotonic_ms(&endMs));
    assert(endMs - startMs < 500);
    const char wake = 'w';
    assert(write(unblockPipe[1], &wake, 1) == 1);
    assert(svc.stop());
    assert(!svc.report().running);
    close(enteredPipe[0]);
    close(enteredPipe[1]);
    close(unblockPipe[0]);
    close(unblockPipe[1]);
    close(b);
    snprintf(path, sizeof(path), "%s/state/manager/gamepad.lock", root);
    assert(!unlink(path));
    snprintf(path, sizeof(path), "%s/state/manager", root);
    assert(!rmdir(path));
    snprintf(path, sizeof(path), "%s/state", root);
    assert(!rmdir(path));
    assert(!rmdir(root));
}
static void records() {
    nbt_gamepad_wire_state s = {};
    s.connected = 1;
    s.buttons = NBT_GAMEPAD_SOUTH;
    s.lx = -100;
    uint8_t r[kStateRecordSize];
    encodeRecord(s, 7, 1000, r);
    nbt_gamepad_wire_state d = decodeRecord(r, sizeof(r), 1200);
    assert(d.connected && d.buttons == NBT_GAMEPAD_SOUTH && d.lx == -100);
    assert(!decodeRecord(r, sizeof(r), 1000 + kStateStaleMs + 1).connected); // stale
    assert(!decodeRecord(r, sizeof(r), 999).connected);                      // from the future
    assert(!decodeRecord(r, sizeof(r) - 1, 1200).connected);                 // short
    r[40] ^= 1;                                                              // torn
    assert(!decodeRecord(r, sizeof(r), 1200).connected);
    r[40] ^= 1;
    r[0] = 'X'; // not ours
    assert(!decodeRecord(r, sizeof(r), 1200).connected);
    s.buttons = 1u << 20; // invalid: published as nothing
    encodeRecord(s, 8, 1000, r);
    assert(!decodeRecord(r, sizeof(r), 1200).connected);
    // The family rides in byte 44; the wire state's byte 3 stays 0 for hosts
    // of the previous release, which read the record and reject it there.
    s.buttons = 0;
    s.family = NBT_GAMEPAD_FAMILY_XBOX;
    encodeRecord(s, 9, 1000, r);
    assert(r[16 + 3] == 0 && r[44] == NBT_GAMEPAD_FAMILY_XBOX);
    nbt_gamepad_wire_state old;
    assert(!nbt_gamepad_wire_decode(r + 16, NBT_GAMEPAD_WIRE_SIZE, &old) && !old.family);
    d = decodeRecord(r, sizeof(r), 1200);
    assert(d.connected && d.family == NBT_GAMEPAD_FAMILY_XBOX);
    r[44] = NBT_GAMEPAD_FAMILY_MAX + 1;
    assert(!decodeRecord(r, sizeof(r), 1200).connected);
    r[44] = 0;
    r[45] = 1;
    assert(!decodeRecord(r, sizeof(r), 1200).connected);
    s.connected = 0;
    encodeRecord(s, 10, 1000, r); // a family without a pad: published as nothing
    assert(!decodeRecord(r, sizeof(r), 1200).connected && !r[44]);
    // The second pad's record carries its number in the wire state.
    s.connected = 1;
    s.pad = 1;
    encodeRecord(s, 11, 1000, r);
    d = decodeRecord(r, sizeof(r), 1200);
    assert(r[16 + 1] == 2 && d.connected && d.pad == 1 && d.family == NBT_GAMEPAD_FAMILY_XBOX);
    // Written one after the other: a host reads its pad's at 48 * pad, and a
    // host of the previous release still reads only the first.
    char path[] = "/tmp/nbt-gamepad-records-XXXXXX";
    const int fd = mkstemp(path);
    assert(fd >= 0);
    s.pad = 0;
    encodeRecord(s, 1, 1000, r);
    assert(pwrite(fd, r, sizeof(r), 0) == static_cast<ssize_t>(sizeof(r)));
    StateReader reader;
    assert(!reader.read(path, 1, 1200).connected && reader.read(path, 1, 1200).pad == 1);
    s.pad = 1;
    s.buttons = NBT_GAMEPAD_NORTH;
    encodeRecord(s, 1, 1000, r);
    assert(pwrite(fd, r, sizeof(r), kStateRecordSize) == static_cast<ssize_t>(sizeof(r)));
    assert(reader.read(path, 0, 1200).connected && !reader.read(path, 0, 1200).buttons);
    assert(reader.read(path, 1, 1200).buttons == NBT_GAMEPAD_NORTH);
    // A record in the other's place counts as none.
    assert(pwrite(fd, r, sizeof(r), 0) == static_cast<ssize_t>(sizeof(r)));
    assert(!reader.read(path, 0, 1200).connected);
    close(fd);
    assert(!unlink(path));
}
static void guiInput() {
    int host = -1, child = -1;
    assert(Service::socket(host, child));
    nbt::gui::GamepadInput input;
    input.attachForTesting(child);
    nbt::gui::UiController ui;
    ui.go(nbt::gui::Apps);
    ui.appCount = 1;
    strcpy(ui.apps[0], "test");
    ui.queued = ui.outstanding = 0;
    ui.clockMs = 100;
    nbt_gamepad_wire_state s = {};
    s.connected = 1;
    uint8_t packet[24];
    const auto sendState = [&]() {
        ++s.sequence;
        assert(nbt_gamepad_wire_encode(&s, packet, sizeof(packet)) == 24);
        assert(send(host, packet, sizeof(packet), 0) == 24);
    };
    sendState();
    s.buttons = NBT_GAMEPAD_SOUTH;
    sendState();
    s.connected = 0;
    s.buttons = 0;
    sendState();
    (void)input.poll(ui, 100, true);
    assert(!ui.holding && ui.queued == 0); // disconnect cancels, never starts
    s.connected = 1;
    sendState();
    s.buttons = NBT_GAMEPAD_SOUTH;
    sendState();
    s.buttons = 0;
    sendState();
    (void)input.poll(ui, 110, true);
    assert(ui.queued == nbt::gui::R_START); // short tap survives a single receive batch
    // Y / Triangle is the controller's OPTION: the focused application's settings.
    ui.queued = 0;
    ui.launching[0] = 0; // the start's wait takes no key
    s.buttons = NBT_GAMEPAD_NORTH;
    sendState();
    s.buttons = 0;
    sendState();
    (void)input.poll(ui, 115, true);
    assert(ui.queued == nbt::gui::R_SETTINGS && !strcmp(ui.settingsApp, "test"));
    // On the gamepad test the pad's buttons are shown, never acted on: B and
    // the D-pad do not leave, A selects nothing, Menu does not go home.
    ui.queued = 0;
    ui.go(nbt::gui::GamepadTest);
    for (const uint32_t button :
         {NBT_GAMEPAD_EAST, NBT_GAMEPAD_LEFT, NBT_GAMEPAD_SOUTH, NBT_GAMEPAD_MENU, 0u}) {
        s.buttons = button;
        sendState();
    }
    assert(input.poll(ui, 120, true)); // pressing counts as activity
    assert(ui.screen == nbt::gui::GamepadTest && !ui.queued && !ui.holding);
    assert(input.state().connected && !input.state().buttons);
    // A second pad moves the menus too, and the test shows the pad last used.
    nbt_gamepad_wire_state t = {};
    t.connected = 1;
    t.pad = 1;
    const auto sendSecond = [&]() {
        ++t.sequence;
        assert(nbt_gamepad_wire_encode(&t, packet, sizeof(packet)) == 24);
        assert(send(host, packet, sizeof(packet), 0) == 24);
    };
    sendSecond();
    t.buttons = NBT_GAMEPAD_WEST;
    sendSecond();
    (void)input.poll(ui, 125, true);
    assert(input.state().pad == 1 && input.state().buttons == NBT_GAMEPAD_WEST);
    t.buttons = 0;
    sendSecond();
    s.buttons = 0;
    sendState(); // the first pad stays connected
    ui.go(nbt::gui::Apps);
    ui.queued = 0;
    t.buttons = NBT_GAMEPAD_SOUTH;
    sendSecond();
    t.buttons = 0;
    sendSecond();
    (void)input.poll(ui, 130, true);
    assert(ui.queued == nbt::gui::R_START);
    close(host);
}
static int serve(const char *root, const char *descriptor, const char *shared) {
    char error[128], *end = NULL;
    const long fd = strtol(descriptor, &end, 10);
    nbt_fs fs;
    if (!end || *end || fd < 3 || fd > 1024 || nbt_fs_init(&fs, root, error, sizeof(error))) {
        return 2;
    }
    Service svc;
    if (!svc.start(&fs, static_cast<int>(fd),
                   std::unique_ptr<UsbTransport>(new (std::nothrow) SimulatedUsb()), shared)) {
        return 1;
    }
    char command;
    while (read(0, &command, 1) == 1 && command != 'q') {
        if (command == 'r') { // the Status page's report: running, owner, lock refused
            const Service::Report r = svc.report();
            printf("report %d %d %d\n", r.running, r.owner, r.lockRefused);
            fflush(stdout);
        }
    }
    svc.stop();
    return 0;
}
/* An application host's relay of the owner's published pads (test_gamepad.py),
 * for an application of bridge 1.5 (`family` 1) or older (0), with both pads
 * (`pads` 2, bridge 1.23) or the first only. */
static int relay(const char *descriptor, const char *shared, const char *family, const char *pads) {
    char *end = NULL;
    const long fd = strtol(descriptor, &end, 10);
    if (!end || *end || fd < 3 || fd > 1024) {
        return 2;
    }
    Relay relay;
    if (!relay.start(static_cast<int>(fd), shared, family && !strcmp(family, "1"),
                     pads && !strcmp(pads, "2") ? 2 : 1)) {
        return 1;
    }
    relay.setActive(true);
    char command;
    while (read(0, &command, 1) == 1 && command != 'q') {
        relay.setActive(command != 'p'); // 'p': paused
    }
    relay.stop();
    return 0;
}
int main(int argc, char **argv) {
    if (!nbt::platform::selectUnitFromEnvironment()) {
        return 2;
    }
    if (argc == 5 && !strcmp(argv[1], "--serve")) {
        return serve(argv[2], argv[3], argv[4]);
    }
    if (argc >= 4 && argc <= 6 && !strcmp(argv[1], "--relay")) {
        return relay(argv[2], argv[3], argc >= 5 ? argv[4] : NULL, argc == 6 ? argv[5] : NULL);
    }
    wire();
    reports();
    input();
    service();
    boundedStop();
    records();
    guiInput();
    puts("gamepad tests: OK");
    return 0;
}
