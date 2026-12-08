// SPDX-License-Identifier: MPL-2.0
#include "nbt/usb/apple_mux.hpp"
#include "support/check.hpp"
#include <string.h>
#include <vector>
using nbt::usb::AppleMux;
static void put32(uint8_t *p, uint32_t v) {
    p[0] = uint8_t(v >> 24);
    p[1] = uint8_t(v >> 16);
    p[2] = uint8_t(v >> 8);
    p[3] = uint8_t(v);
}
static std::vector<uint8_t> version(unsigned v) {
    std::vector<uint8_t> out(20, 0);
    out[7] = 20;
    out[11] = uint8_t(v);
    return out;
}
static std::vector<uint8_t> segment(unsigned v, uint8_t flags, uint32_t seq, uint32_t ack,
                                    size_t payload = 0, uint16_t window = 256,
                                    unsigned source = 0) {
    const size_t h = v == 2 ? 16 : 8;
    std::vector<uint8_t> out(h + 20 + payload, 0);
    out[3] = 6;
    put32(&out[4], uint32_t(out.size()));
    if (v == 2) {
        put32(&out[8], 0xfeedface);
    }
    uint8_t *tcp = &out[h];
    tcp[0] = uint8_t(17651 >> 8);
    tcp[1] = uint8_t(17651 & 255);
    tcp[2] = 0xc0;
    tcp[3] = uint8_t(source);
    put32(tcp + 4, seq);
    put32(tcp + 8, ack);
    tcp[12] = 0x50;
    tcp[13] = flags;
    tcp[14] = uint8_t(window >> 8);
    tcp[15] = uint8_t(window);
    if (payload) {
        memset(tcp + 20, 'x', payload);
    }
    return out;
}
static bool feed(AppleMux &mux, const std::vector<uint8_t> &data) {
    return mux.ingest(&data[0], data.size());
}
static void drain(AppleMux &mux) {
    while (!mux.output().empty()) {
        mux.sent();
    }
}
static bool run() {
    for (unsigned v = 1; v <= 2; ++v) {
        AppleMux mux;
        mux.start();
        TEST_CHECK(mux.outputSize() == 20 && mux.output()[11] == 2 && !mux.ready());
        drain(mux);
        const std::vector<uint8_t> hello = version(v);
        for (size_t i = 0; i < hello.size(); ++i) {
            TEST_CHECK(mux.ingest(&hello[i], 1));
        }
        if (v == 2) {
            TEST_CHECK(mux.outputSize() == 17 && mux.output()[3] == 2 && mux.output()[16] == 7);
            mux.sent();
            TEST_CHECK(mux.output()[13] == 1); // setup seq0, SYN seq1
        }
        TEST_CHECK(mux.outputSize() == (v == 2 ? 36 : 28));
        drain(mux);
        TEST_CHECK(feed(mux, segment(v, 18, 123, 1)) && mux.ready());
        drain(mux);
        TEST_CHECK(mux.writable() == 8192);
        const uint8_t body[] = {1, 2, 3};
        TEST_CHECK(mux.send(body, 3) && !mux.writable());
        drain(mux);
        // The next segment does not wait for the phone's acknowledgement.
        TEST_CHECK(mux.writable() == 8192);
        TEST_CHECK(feed(mux, segment(v, 16, 124, 4, 3)));
        TEST_CHECK(mux.input().size() == 3 && mux.input()[0] == 'x');
        drain(mux);
        TEST_CHECK(mux.consumed(3) && mux.input().empty() && mux.writable() == 8192);
        TEST_CHECK(!mux.consumed(1));
        TEST_CHECK(feed(mux, segment(v, 16, 127, 4, 0, 0)) && !mux.writable());
        TEST_CHECK(feed(mux, segment(v, 16, 127, 4)) && mux.writable());
        // Never more in flight than the window the phone gave.
        TEST_CHECK(feed(mux, segment(v, 16, 127, 4, 0, 1)) && mux.writable() == 256);
        const std::vector<uint8_t> much(200, 7);
        TEST_CHECK(mux.send(&much[0], much.size()));
        drain(mux);
        TEST_CHECK(mux.writable() == 56 && !mux.send(&much[0], much.size()));
        TEST_CHECK(feed(mux, segment(v, 16, 127, 204, 0, 1)) && mux.writable() == 256);
        TEST_CHECK(!feed(mux, segment(v, 16, 127, 5))); // forged future ACK
        mux.start();
        drain(mux);
        TEST_CHECK(feed(mux, version(v)));
        drain(mux);
        // Listener refused: the link stays, the next attempt uses another port.
        TEST_CHECK(feed(mux, segment(v, 4, 0, 0)) && mux.refused() && !mux.ready());
        TEST_CHECK(mux.output().empty() && !mux.finish() && !mux.writable());
        TEST_CHECK(mux.connect() && !mux.refused() && !mux.connect());
        const size_t h = v == 2 ? 16 : 8;
        TEST_CHECK(mux.output()[h + 1] == 1 && mux.output()[h + 13] == 2); // SYN from 49153
        drain(mux);
        TEST_CHECK(feed(mux, segment(v, 20, 0, 0)) && !mux.refused()); // the old port's reset
        TEST_CHECK(feed(mux, segment(v, 18, 9, 1, 0, 256, 1)) && mux.ready());
        drain(mux);
        TEST_CHECK(mux.send(body, 3));
    }
    AppleMux mux;
    mux.start();
    drain(mux);
    TEST_CHECK(!feed(mux, version(3)));
    const uint8_t oversized[] = {0, 0, 0, 0, 0, 1, 0, 1, 0};
    mux.start();
    TEST_CHECK(!mux.ingest(oversized, 8));
    mux.start();
    drain(mux);
    TEST_CHECK(feed(mux, version(2)));
    drain(mux);
    TEST_CHECK(feed(mux, segment(2, 18, 0, 1)));
    drain(mux);
    // Full receive window, no overwrite, reopening emits an ACK.
    TEST_CHECK(feed(mux, segment(2, 16, 1, 1, 32768)));
    drain(mux);
    TEST_CHECK(feed(mux, segment(2, 16, 32769, 1, 32768)));
    drain(mux);
    TEST_CHECK(mux.input().size() == 65536 && mux.consumed(256) && mux.outputSize() == 36);
    drain(mux);
    TEST_CHECK(!feed(mux, segment(2, 16, 65537, 1, 257)));
    TEST_CHECK(mux.finish());
    TEST_CHECK(mux.output()[29] == 4); // app TCP RST, no USB device reset
    // Reinitialization drops all old stream data and sequence state.
    mux.start();
    TEST_CHECK(mux.input().empty() && !mux.ready());
    return true;
}
int main() {
    TEST_RUN(run);
    return 0;
}
