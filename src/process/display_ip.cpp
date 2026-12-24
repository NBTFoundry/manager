// SPDX-License-Identifier: MPL-2.0
#include "nbt/core/unique_fd.hpp"
#include "nbt/log.h"
#include "nbt/process/display.hpp"
#include "nbt/process/someip_service.hpp"
#include <new>
#include <poll.h>
#include <stdio.h>
#include <sys/socket.h>
namespace nbt {
namespace process {
namespace {
// One next maneuver. Construct its resources and references from scratch.
// No stored routes, lane lists, coordinates or changes to instance ownership.
struct Body {
    uint8_t bytes[320];
    unsigned size;
    Body() : bytes(), size(0) {
        word(200);
    }
    void byte(unsigned v) {
        bytes[size++] = uint8_t(v);
    }
    void half(unsigned v) {
        byte(v >> 8);
        byte(v);
    }
    void word(unsigned v) {
        half(v >> 16);
        half(v);
    }
    void model(unsigned type, unsigned tag, unsigned subtype = 0) {
        word(type << 24);
        byte(subtype ? subtype : type);
        word(0);
        word(tag);
        word(type << 24);
        byte(subtype ? subtype : type);
    }
    void string(const char *text) {
        unsigned n = size;
        word(0);
        half(0xfeff);
        for (unsigned i = 0; text[i] && size < n + 86; i++) {
            unsigned char c = uint8_t(text[i]);
            if (c < 128) {
                half(c);
            } else if (c >= 192) {
                half('?');
            }
        }
        half(0);
        bytes[n + 3] = uint8_t(size - n - 4);
    }
};
unsigned direction(unsigned turn) {
    if (turn <= 2) {
        return 1;
    }
    if (turn <= 6) {
        return 2 + (turn % 2 == 0);
    }
    if (turn <= 8) {
        return turn - 1;
    }
    if (turn <= 10) {
        return turn - 5;
    }
    if (turn <= 12) {
        return turn - 3;
    }
    if (turn == 21 || turn == 22) {
        return turn + 7;
    }
    if (turn == 25 || turn == 26) {
        return turn + 12;
    }
    if (turn == 27 || turn == 28) {
        return turn + 5;
    }
    return turn == 39 ? 10 : 0;
}
class Guidance : public Display {
    const char *dir_;
    SomeipService service_;
    core::UniqueFd socket_;
    uint16_t session_;
    unsigned lines_;
    nbt_hud_frame previous_;
    // One debug-log line as the panel appears and goes; a car that keeps turning it on and off
    // does not fill the log.
    bool told(const char *what, bool done) {
        if (lines_ < 60) {
            lines_++;
            nbt_logf("display: cluster panel %s%s", what, done ? "" : ": no answer or refused");
        }
        return done;
    }
    bool wire(uint8_t kind, const uint8_t *payload, size_t size) {
        uint8_t record[400];
        int n = nbt_someip_wire_encode(kind, 0, 0, payload, size, record, sizeof(record));
        return n > 0 && send(socket_.get(), record, size_t(n), 0) == n;
    }
    bool request(unsigned method, Body &body) {
        if (!guidanceIdle(dir_)) {
            return false;
        }
        if (body.size >= 17) {
            body.bytes[12] = uint8_t(body.size - 17);
        }
        if (!++session_) {
            session_ = 1;
        }
        Body message;
        message.size = 0;
        message.half(0xb006);
        message.half(method);
        message.word(body.size + 8);
        message.half(0x4e46);
        message.half(session_);
        message.half(257);
        message.half(0);
        if (body.size > sizeof(message.bytes) - 16) {
            return false;
        }
        memcpy(message.bytes + 16, body.bytes, body.size);
        if (!wire(NBT_SOMEIP_SEND, message.bytes, 16 + body.size)) {
            return false;
        }
        for (int i = 0; i < 4; i++) {
            struct pollfd fd = {socket_.get(), POLLIN, 0};
            if (poll(&fd, 1, 120) <= 0) {
                return false;
            }
            uint8_t buf[NBT_SOMEIP_WIRE_MAX];
            ssize_t n = recv(fd.fd, buf, sizeof(buf), 0);
            nbt_someip_datagram d;
            if (n <= 0 || nbt_someip_wire_decode(buf, size_t(n), &d) || d.link || d.argument) {
                return false;
            }
            if (d.kind == NBT_SOMEIP_OPENED) {
                continue;
            }
            nbt_someip_header h;
            if (d.kind != NBT_SOMEIP_RECV || nbt_someip_message_parse(d.payload, d.size, &h)) {
                return false;
            }
            if (h.service == 65535 && h.method == 0x8000) {
                continue;
            }
            const bool ours = h.service == 0xb006 && h.method == method && h.client == 0x4e46 &&
                              h.session == session_;
            if (!ours || h.type != 128 || h.code) {
                nbt_logf("display: cluster answers method %u: type %u, code %u", method,
                         unsigned(h.type), unsigned(h.code));
                return false;
            }
            return true;
        }
        return false;
    }
    bool state(unsigned status) {
        Body b;
        b.model(33, 2);
        b.word(status == 2 || status == 7 ? 15u << 24 : UINT32_MAX);
        b.word(UINT32_MAX);
        b.byte(status);
        b.word(0);
        b.word(1u << 31);
        b.word(0);
        b.word(0);
        b.word(0xffefffff);
        b.word(UINT32_MAX);
        b.word(UINT32_MAX);
        return request(9, b);
    }
    // The destination iDrive announces before a guidance and takes back after it: none, 0 away.
    // Fields without a known meaning hold what the cluster accepts from iDrive.
    bool destination() {
        Body b;
        b.model(17, 1);
        b.word(0);
        b.word(0);
        b.half(0xb3);
        b.string("0");
        b.half(0x1ff);
        b.byte(0);
        for (int i = 0; i < 5; i++) {
            b.word(0);
        }
        b.word(0x6e8c);
        b.word(0);
        b.half(1);
        return request(9, b);
    }
    // iDrive's whole end of a guidance. After states 5 and 0 alone clusters answered the next
    // guidance but showed nothing: RPM and gear gone for good after reversing (discussion #7).
    bool finish() {
        return state(7) && state(5) && state(0) && commit(false) && destination();
    }
    bool begin() {
        Body allocate;
        allocate.word(3u << 24);
        allocate.byte(3);
        return destination() && state(1) && destination() && request(2, allocate);
    }
    bool commit(bool visible) {
        Body list, flush;
        list.model(32, 1);
        list.word(visible);
        list.half(visible);
        list.word(visible ? 4 : 0);
        if (visible) {
            list.word(15u << 24);
        }
        list.word(0);
        list.word(0);
        list.half(0);
        return request(12, list) && request(4, flush);
    }
    bool update(const nbt_hud_frame &f) {
        const bool turn = f.kind == NBT_HUD_TURN;
        char line[100], metres[16] = {};
        displayText(f, line);
        if (turn) {
            snprintf(metres, sizeof(metres), "%u", unsigned(nbt_hud_number(f)));
        }
        Body road, ref, dist, next;
        road.model(3, 4);
        road.half(0x656e);
        road.string(line);
        ref.model(39, 2, 40);
        ref.half(0);
        ref.word(10);
        ref.word(4);
        ref.word(3u << 24);
        ref.half(0);
        dist.model(29, 4);
        dist.byte(255);
        double value = turn ? double(nbt_hud_number(f)) : 0;
        uint64_t bits = 0;
        memcpy(&bits, &value, sizeof(bits));
        dist.word(unsigned(bits >> 32));
        dist.word(unsigned(bits));
        dist.word(5);
        dist.half(0x2143);
        dist.byte(100);
        dist.byte(100);
        dist.byte(100);
        dist.string(metres);
        dist.byte(3);
        dist.word(0);
        dist.word(0);
        next.model(15, 1);
        next.half(0);
        next.word(UINT32_MAX);
        next.byte(1);
        next.word(UINT32_MAX);
        next.byte(turn ? direction(f.detail) : 0);
        next.word(39u << 24);
        next.word(UINT32_MAX);
        next.word(UINT32_MAX);
        next.word(29u << 24);
        next.word(0);
        next.word(0);
        next.word(0);
        return request(3, road) && request(14, ref) && request(10, dist) && request(10, next) &&
               commit(true) && state(2);
    }

public:
    explicit Guidance(const char *dir) : dir_(dir), session_(0), lines_(0), previous_() {
    }
    bool open() {
        int pair[2];
        nbt_someip_policy policy;
        if (nbt_someip_policy_parse("kombi:b006:0002-0004+0009-000a+000c+000e", &policy) ||
            socketpair(AF_UNIX, SOCK_DGRAM, 0, pair)) {
            return false;
        }
        socket_.reset(pair[0]);
        core::UniqueFd owner(pair[1]);
        if (!service_.start("display", policy, pair[1])) {
            return false;
        }
        owner.release();
        return true;
    }
    unsigned capabilities() const override {
        return 7;
    }
    bool tick(const nbt_hud_packet &p, uint64_t) override {
        const nbt_hud_frame &f = p.frame;
        if (f.kind == NBT_HUD_YIELD) {
            if (previous_.kind && !wire(NBT_SOMEIP_CLOSE, NULL, 0)) {
                return false;
            }
            previous_.kind = NBT_HUD_CLEAR;
            return true;
        }
        if (!f.kind && !previous_.kind) {
            return true;
        }
        memcpy(previous_.time, f.time, sizeof(f.time));
        if (!memcmp(&previous_, &f, sizeof(f))) {
            return true;
        }
        const uint8_t name[] = {'k', 'o', 'm', 'b', 'i'};
        if (!previous_.kind && !wire(NBT_SOMEIP_OPEN, name, sizeof(name))) {
            return false;
        }
        if (!f.kind) {
            if (!told("cleared", finish())) {
                return false;
            }
        } else if (!previous_.kind) {
            if (!told("shown", begin() && update(f))) {
                return false;
            }
        } else if (!update(f)) {
            return false;
        }
        if (!f.kind && !wire(NBT_SOMEIP_CLOSE, NULL, 0)) {
            return false;
        }
        previous_ = f;
        return true;
    }
};
} // namespace
std::unique_ptr<Display> ipDisplay(const char *dir) {
    std::unique_ptr<Guidance> g(new (std::nothrow) Guidance(dir));
    if (!g || !g->open()) {
        return std::unique_ptr<Display>();
    }
    return std::unique_ptr<Display>(g.release());
}
} // namespace process
} // namespace nbt
