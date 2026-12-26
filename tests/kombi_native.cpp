// SPDX-License-Identifier: MPL-2.0
#include "nbt/kombi/bytes.hpp"
#include "nbt/kombi/conditions.hpp"
#include "nbt/kombi/gate.hpp"
#include "nbt/kombi/pip.hpp"
#include <assert.h>
#include <poll.h>
#include <string.h>

void screenTests();
void sharedDisplayTests();
void sessionTests();
namespace {
using namespace nbt::kombi;
uint8_t surface[480 * 3200];
uint8_t canvas[NBT_HUD_CANVAS_BYTES];

void permissions() {
    Conditions conditions = {};
    uint64_t now = 1100;
    assert(!strcmp(conditions.decision(now), "unknown"));
    assert(conditions.update("driving.speedActual", "{\"speedActual\":0}", 1000));
    assert(conditions.update("driving.gear", "{\"gear\":3}", 1100));
    assert(conditions.update("sensors.PDCStatus", "{\"PDCStatus\":0}", 1100));
    assert(conditions.update("navigation.guidanceStatus", "{\"guidanceStatus\":0}", 1100));
    assert(!strcmp(conditions.decision(now), "parked") && now == 1000);
    now = 4001;
    assert(!strcmp(conditions.decision(now), "unknown"));
    now = 1200;
    assert(conditions.update("driving.speedActual", "{\"speedActual\":1}", 1200));
    assert(!strcmp(conditions.decision(now), "leaving"));
    now = 1300;
    assert(conditions.update("driving.gear", "{\"gear\":2}", 1300));
    assert(!strcmp(conditions.decision(now), "parking"));
    now = 1400;
    assert(conditions.update("navigation.guidanceStatus", "{\"guidanceStatus\":1}", 1400));
    assert(!strcmp(conditions.decision(now), "navigation"));
    now = 1500;
    assert(conditions.update("driving.gear", "{\"gear\":3}x", 1500));
    assert(!strcmp(conditions.decision(now), "unknown"));
    assert(Gate::parse("1000 parked\n", 12, 1100, 1000) == Vehicle::Parked);
    assert(Gate::parse("1000 parked\n", 12, 1100, 1050) == Vehicle::Unknown);
    assert(Gate::parse("1000 parked\n", 12, 999, 1) == Vehicle::Unknown);
    assert(Gate::parse("1000 parked\n", 12, 4001, 1) == Vehicle::Unknown);
    assert(Gate::parse("1000 leaving\n", 13, 1100, 1) == Vehicle::LeavingPark);
    assert(Gate::parse("1000 parked!", 12, 1100, 1) == Vehicle::Unknown);
}
void driving() {
    Conditions c = {};
    assert(c.update("driving.speedActual", "{\"speedActual\":0}", 1000));
    assert(c.update("sensors.PDCStatus", "{\"PDCStatus\":0}", 1000));
    assert(c.update("navigation.guidanceStatus", "0", 1000));
    const auto check = [&](const char *name, const char *value, const char *expected) {
        uint64_t now = 1100;
        assert(c.update(name, value, now));
        assert(!strcmp(c.decision(now), expected));
    };
    check("driving.gear", "{\"gear\":5}", "driving");
    check("driving.speedActual", "{\"speedActual\":62}", "driving");
    check("driving.gear", "{\"gear\":8}", "driving");
    check("driving.gear", "{\"gear\":12}", "driving");
    check("navigation.guidanceStatus", "1", "navigation");
    check("navigation.guidanceStatus", "{\"guidanceStatus\":0}", "driving");
    check("sensors.PDCStatus", "{\"PDCStatus\":1}", "parking");
    check("sensors.PDCStatus", "{\"PDCStatus\":0}", "driving");
    check("driving.gear", "{\"gear\":2}", "parking");
    check("driving.gear", "{\"gear\":1}", "leaving");
    check("driving.gear", "{\"gear\":4}", "unknown");
    check("driving.gear", "{\"gear\":13}", "unknown");
    check("driving.gear", "{\"gear\":5}", "driving");
    check("driving.speedActual", "{\"speedActual\":-1}", "unknown");
    check("driving.speedActual", "{\"speedActual\":0}", "driving");
    check("driving.gear", "{\"gear\":3}", "parked");
    assert(Gate::parse("1000 driving\n", 13, 1100, 1000) == Vehicle::Driving);
    assert(Gate::parse("1000 driving\n", 13, 4001, 1000) == Vehicle::Unknown);
    assert(Gate::parse("1000 driving\n", 13, 1100, 1050) == Vehicle::Unknown);
}
void navigationFormats() {
    Conditions conditions = {};
    assert(conditions.update("driving.speedActual", "{\"speedActual\":0}", 1000));
    assert(conditions.update("driving.gear", "{\"gear\":3}", 1000));
    assert(conditions.update("sensors.PDCStatus", "{\"PDCStatus\":0}", 1000));
    const auto check = [&](const char *json, const char *decision) {
        uint64_t now = 1100;
        assert(conditions.update("navigation.guidanceStatus", json, now));
        assert(!strcmp(conditions.decision(now), decision));
    };
    check("0", "parked");
    check(" { \"guidanceStatus\" : 0 } ", "parked");
    check("1", "navigation");
    check("{\"guidanceStatus\": 1}", "navigation");
    check(nullptr, "unknown");
    check("{\"guidanceStatus\": 0, \"guidanceStatus\": 1}", "unknown");
    check("{\"guidanceStatus\":0}x", "unknown");
    check("{\"guidance Status\":0}", "unknown");
    check("00", "unknown");
    check("0 1", "unknown");
    check("-1", "unknown");
    check("65536", "unknown");
    check("0", "parked");
    uint64_t expired = 4101;
    assert(!strcmp(conditions.decision(expired), "unknown"));
}
void frames() {
    memset(canvas, 0xac, sizeof(canvas));
    assert(!compose(1, 1, canvas, 3, surface, 3200, sizeof(surface)));
    assert(!compose(4, 1, canvas, sizeof(canvas), surface, 3200, sizeof(surface)));
    assert(!compose(3, 1, canvas, sizeof(canvas), surface, 3200, sizeof(surface) - 1));
    for (uint8_t target = 1; target <= 3; ++target) {
        unsigned w, h;
        assert(dimensions(target, w, h));
        assert(compose(target, 0xface, canvas, sizeof(canvas), surface, 3200, sizeof(surface)));
        assert(get16(surface) == 0xface && surface[4] == (target == 1 ? 0 : 1) && surface[7] == 1);
        assert(get32(surface + 16) == (target == 1 ? 4001u : 4002u));
        assert(surface[84] == 0 && surface[3200] == 0xac && surface[3200 + w * 4] == 0);
        assert(surface[3200 * h + w * 4 - 1] == 0xac && surface[3200 * (h + 1)] == 0);
        assert(compose(target, 0, nullptr, 0, surface, 3200, sizeof(surface)) && !surface[3200]);
    }
}
void protocol() {
    Command cmd;
    assert(guidance(cmd, 0, false, 0) && cmd.method == 1 && cmd.size <= 128);
    const uint16_t setup[] = {2, 3, 9, 9, 10, 11, 10, 10, 12, 4, 9},
                   cancel[] = {11, 9, 9, 9, 12, 4, 9};
    static_assert(sizeof(setup) / sizeof(*setup) == SetupCount &&
                      sizeof(cancel) / sizeof(*cancel) == CancelCount,
                  "all steps covered");
    for (unsigned phase = 0; phase < 2; ++phase) {
        const unsigned n = phase ? CancelCount : SetupCount;
        for (unsigned i = 0; i < n; ++i) {
            assert(guidance(cmd, 123, phase != 0, i));
            assert(cmd.method == (phase ? cancel[i] : setup[i]) && get32(cmd.bytes) == 123);
            if (cmd.size >= 22) {
                assert(get32(cmd.bytes + 9) == cmd.size - 17);
                assert(!memcmp(cmd.bytes + 4, cmd.bytes + 17, 5));
            }
        }
        assert(!guidance(cmd, 123, phase != 0, n));
    }
    assert(guidance(cmd, 1, false, 1) && get16(cmd.bytes + 22) == 800 &&
           get16(cmd.bytes + 24) == 480 && cmd.bytes[27] == 1);
    assert(guidance(cmd, 2, false, 5) && get32(cmd.bytes + 35) == 0x02000000);
    const Endpoints local = {"127.0.0.1", "127.0.0.1", 0, 0, 0};
    const Endpoints invalid = {"invalid", "127.0.0.1", 0, 0, 0};
    assert(Network(local).hasSource() && !Network(invalid).hasSource());
    // A picture must not generate a turn prompt on a second display.
    assert(guidance(cmd, 2, false, 7) && cmd.method == 10 && cmd.size > 33 && cmd.bytes[8] == 15 &&
           cmd.bytes[21] == 15 && !cmd.bytes[33]);
    // No captured route identifiers, road text, distance bar or turn.
    assert(get32(cmd.bytes + 34) == UINT32_MAX && get32(cmd.bytes + 38) == (34u << 24) &&
           get32(cmd.bytes + 42) == (7u << 24) && get32(cmd.bytes + 46) == (29u << 24));
    assert(guidance(cmd, 200, false, 3) && cmd.bytes[8] == 17 && cmd.size == 73 &&
           get32(cmd.bytes + 32) == 4 && get32(cmd.bytes + 36) == 0xfeff0000);
    for (unsigned i = 42; i < cmd.size; ++i) {
        assert(!cmd.bytes[i]);
    }
    assert(guidance(cmd, 200, false, 6) && cmd.bytes[8] == 29 && cmd.bytes[22] == 255);
    assert(guidance(cmd, 200, false, 8) && cmd.bytes[8] == 32 && get32(cmd.bytes + 22) == 1);
    assert(guidance(cmd, 200, true, 0) && cmd.size == 71 && cmd.method == 11 &&
           get32(cmd.bytes + 35) == UINT32_MAX);
    assert(guidance(cmd, 200, false, 10) && cmd.bytes[30] == 2);
    const unsigned states[] = {7, 5, 0};
    for (unsigned i = 0; i < 3; ++i) {
        assert(guidance(cmd, 200, true, i + 1) && cmd.bytes[8] == 33 && cmd.bytes[30] == states[i]);
        assert(get32(cmd.bytes + 22) == (i ? UINT32_MAX : 15u << 24));
        assert(get32(cmd.bytes + 35) == 0x80000000u);
    }
    assert(guidance(cmd, 200, true, 4) && cmd.bytes[8] == 32 && cmd.size == 42 &&
           !get32(cmd.bytes + 22));
    assert(guidance(cmd, 200, true, 5) && cmd.size == 4 && cmd.method == 4);
    assert(guidance(cmd, 200, true, 6) && cmd.bytes[8] == 17 && cmd.size == 75 &&
           get32(cmd.bytes + 32) == 6 && get32(cmd.bytes + 36) == 0xfeff0030);
    assert(!guidance(cmd, 0, true, 0) && !guidance(cmd, UINT32_MAX, false, 0));
    // Only the matching checkResource error can identify a missing
    // configured handle. Reject session mix-ups and malformed successes.
    Packet error = {};
    error.size = 16;
    put32(error.data, 0xb0060002u);
    put32(error.data + 4, 8);
    put32(error.data + 8, 0x434e0001u);
    put16(error.data + 12, 0x0101);
    put16(error.data + 14, 0x8121);
    assert(error.response(2, 0x434e0001u) == Response::InvalidHandle);
    assert(error.response(1, 0x434e0001u) == Response::Failed);
    assert(error.response(2, 0x434e0002u) == Response::Failed);
    error.data[15] = 0x22;
    assert(error.response(2, 0x434e0001u) == Response::Failed);
    error.data[14] = 0x80;
    assert(error.response(2, 0x434e0001u) == Response::Failed);
    error.data[15] = 0;
    assert(error.response(2, 0x434e0001u) == Response::Accepted);
    error.size = 17;
    assert(error.response(2, 0x434e0001u) == Response::Failed);
    Packet p = {};
    p.size = 29;
    put32(p.data, 0xb0098001);
    put32(p.data + 4, 21);
    p.data[12] = p.data[13] = 1;
    p.data[14] = 2;
    put16(p.data + 24, 277);
    put16(p.data + 26, 160);
    assert(p.sink() == 1);
    p.data[28] = 1;
    assert(!p.sink());
    put16(p.data + 24, 460);
    put16(p.data + 26, 237);
    assert(p.sink() == 3);
    p.data[15] = 1;
    assert(!p.sink());
    p.data[15] = 0;
    p.data[7] = 19;
    assert(!p.sink());
}
} // namespace
int main() {
    permissions();
    driving();
    navigationFormats();
    frames();
    protocol();
    screenTests();
    sharedDisplayTests();
    sessionTests();
}
