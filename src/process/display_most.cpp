// SPDX-License-Identifier: MPL-2.0
#include "nbt/core/unique_fd.hpp"
#include "nbt/log.h"
#include "nbt/most_service.h"
#include "nbt/most_wire.h"
#include "nbt/process/display.hpp"
#include "nbt/process/terminal.hpp"
#include <fcntl.h>
#include <new>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/socket.h>
namespace nbt {
namespace process {
namespace {
class RingDisplay : public Display {
    core::UniqueFd bus_;
    Transaction batch_;
    nbt_hud_packet last_;
    unsigned self_, node_, instance_, shown_, index_, serial_;
    uint64_t deadline_, quiet_;
    bool bitmap_, f15_, compact_, factory_, started_;
    // For the debug log: what the car's terminal offers and answers.
    enum { kNotes = 60 };
    unsigned notes_, sent_, terminals_;
    uint64_t begun_;
    void note(const char *format, ...) __attribute__((format(printf, 2, 3))) {
        if (notes_ >= kNotes) {
            return;
        }
        char line[160];
        va_list args;
        va_start(args, format);
        vsnprintf(line, sizeof(line), format, args);
        va_end(args);
        nbt_logf("display: %s%s", line, ++notes_ == kNotes ? " (last note)" : "");
    }
    // Every HUD terminal of the car: another instance than ours names the other profile.
    void noteTerminals(const nbt_most_wire_entry *entries, long count) {
        char list[96] = "";
        size_t used = 0;
        unsigned sum = 1;
        for (long i = 0; i < count; i++) {
            if (entries[i].key >> 8 != 0x82) {
                continue;
            }
            sum = sum * 31 + (unsigned(entries[i].key) << 16 | entries[i].address);
            if (used + 16 < sizeof(list)) {
                used +=
                    size_t(snprintf(list + used, sizeof(list) - used, " 82/%02X at %04X",
                                    unsigned(entries[i].key & 255), unsigned(entries[i].address)));
            }
        }
        if (sum != terminals_) {
            terminals_ = sum;
            note("HUD terminals in the car:%s; this profile uses 82/%02X", list[0] ? list : " none",
                 instance_);
        }
    }
    // An answer that is not the expected acknowledgement.
    void noteAnswer(const nbt_most_wire_message &m) {
        char hex[25] = "";
        for (unsigned i = 0; i < m.length && i < 12; i++) {
            snprintf(hex + 2 * i, 3, "%02x", m.data[i]);
        }
        note("terminal answers %03X op %u: %s", unsigned(m.fkt), unsigned(m.op), hex);
    }
    void forget() {
        batch_.count = index_ = shown_ = 0;
        deadline_ = 0;
        last_.frame.kind = NBT_HUD_CLEAR;
    }
    bool receive() {
        for (unsigned i = 0; i < 64; i++) {
            uint8_t bytes[NBT_MOST_WIRE_RECORD_MAX + 1];
            ssize_t n = recv(bus_.get(), bytes, sizeof(bytes), 0);
            if (n < 0) {
                break;
            }
            switch (nbt_most_wire_type(bytes, size_t(n))) {
            case NBT_MOST_WIRE_STATE: {
                nbt_most_wire_state state;
                if (nbt_most_wire_decode_state(bytes, size_t(n), &state)) {
                    note("bad link record");
                    return false;
                }
                if (state.link != NBT_MOST_LINK_UP || state.address != self_) {
                    forget();
                    node_ = 0;
                    self_ = state.link == NBT_MOST_LINK_UP ? state.address : 0;
                }
                break;
            }
            case NBT_MOST_WIRE_REGISTRY: {
                nbt_most_wire_entry entries[NBT_MOST_WIRE_REGISTRY_MAX];
                long count = nbt_most_wire_decode_registry(bytes, size_t(n), entries,
                                                           NBT_MOST_WIRE_REGISTRY_MAX);
                unsigned address = 0;
                noteTerminals(entries, count);
                for (long j = 0; j < count; j++) {
                    if (entries[j].key == 0x8200 + instance_ && entries[j].address >= 256 &&
                        entries[j].address < 0x5000) {
                        if (address && address != entries[j].address) {
                            note("two terminals for this profile");
                            return false;
                        }
                        address = entries[j].address;
                    }
                }
                if (address != node_) {
                    forget();
                    node_ = address;
                }
                break;
            }
            case NBT_MOST_WIRE_RESULT: {
                nbt_most_wire_result result;
                if (nbt_most_wire_decode_result(bytes, size_t(n), &result) ||
                    result.code != NBT_MOST_SENT) {
                    note("a command was not sent (code %u)", unsigned(result.code));
                    return false;
                }
                break;
            }
            case NBT_MOST_WIRE_MESSAGE: {
                nbt_most_wire_message m;
                if (nbt_most_wire_decode_message(bytes, size_t(n), &m) || m.fblock != 130 ||
                    m.inst != instance_) {
                    break;
                }
                if (m.dst == node_ && m.src != self_ && m.op == 6 && m.fkt == 0x204 &&
                    m.length == 3 && !m.data[0] &&
                    m.data[1] == (bitmap_ ? (instance_ ? 38 : 16) : 1)) {
                    factory_ = m.data[2] != 0;
                    note("iDrive %s its own panel", factory_ ? "shows" : "hides");
                    forget();
                }
                if (m.src == node_ && m.dst == self_ &&
                    (m.op == 9 || m.op == 15 ||
                     (m.op == 13 && m.fkt == 0xc05 &&
                      (!deadline_ || m.length != 4 || m.data[2] ||
                       m.data[3] != batch_.commands[index_].bytes[7])))) {
                    noteAnswer(m);
                }
                if (!deadline_ || m.src != node_ || m.dst != self_ || m.fkt != 0xc05) {
                    break;
                }
                if (m.op == 15) {
                    return false;
                }
                const Command &sent = batch_.commands[index_];
                if (m.op == 13 && m.length == 4 && !m.data[0] && m.data[1] == sent.bytes[1] &&
                    m.data[3] == sent.bytes[7]) {
                    if (m.data[2]) {
                        return false;
                    }
                    deadline_ = 0;
                    index_++;
                }
                break;
            }
            }
        }
        return true;
    }
    bool transmit(const Command &c, uint64_t now) {
        uint8_t buf[256];
        nbt_most_wire_message m = nbt_most_wire_message();
        m.fblock = 130;
        m.inst = uint8_t(instance_);
        m.fkt = uint16_t(c.method);
        m.dst = uint16_t(node_);
        m.op = 6;
        m.request = ++serial_;
        m.data = c.bytes;
        m.length = c.size;
        long len = nbt_most_wire_encode_message(NBT_MOST_WIRE_SEND, &m, buf, sizeof(buf));
        if (len <= 0 || send(bus_.get(), buf, size_t(len), 0) != len ||
            nbt_most_service_poll(now)) {
            return false;
        }
        if (c.method == 0xc05) {
            deadline_ = now + 800;
        } else {
            if (bitmap_ && c.method == 0x204 && c.bytes[2] && c.bytes[1] != (instance_ ? 38 : 16)) {
                shown_ = c.bytes[1];
            }
            index_++;
        }
        return true;
    }

public:
    explicit RingDisplay(const char *profile)
        : batch_(), last_(), self_(0), node_(0), instance_(!strcmp(profile, "6wb-nbt") ? 2 : 0),
          shown_(0), index_(0), serial_(0), deadline_(0), quiet_(0),
          bitmap_(!strncmp(profile, "6wb", 3)), f15_(!strcmp(profile, "6wa-f15")),
          compact_(!strcmp(profile, "6wa-f30")), factory_(false), started_(false), notes_(0),
          sent_(0), terminals_(0), begun_(0) {
    }
    ~RingDisplay() {
        if (started_) {
            nbt_most_service_stop();
        }
    }
    bool open() {
        const char *rules = bitmap_
                                ? (instance_ ? "rx:82.02.*,tx:82.02.204,tx:82.02.C05,tx:82.02.C07"
                                             : "rx:82.00.*,tx:82.00.204,tx:82.00.C05,tx:82.00.C07")
                                : "rx:82.00.*,tx:82.00.204,tx:82.00.210,tx:82.00.218,tx:82.00.219,"
                                  "tx:82.00.21B,tx:82.00.21C,tx:82.00.21D,tx:82.00.220";
        nbt_most_policy policy;
        int host, app;
        if (nbt_most_policy_parse(rules, &policy) || nbt_most_service_socket(&host, &app)) {
            return false;
        }
        bus_.reset(app);
        core::UniqueFd owner(host);
        const char *lib = NULL;
#ifdef NBT_TESTING
        lib = getenv("NBT_TEST_DSI_LIBRARY");
#endif
        if (fcntl(app, F_SETFL, O_NONBLOCK) ||
            nbt_most_service_start(lib, "display", &policy, host, -1, 0)) {
            return false;
        }
        owner.release();
        started_ = true;
        return true;
    }
    unsigned capabilities() const override {
        return self_ && node_ && !factory_
                   ? (bitmap_ ? NBT_HUD_GRAPHICS | NBT_HUD_MAP | NBT_HUD_INSTRUMENTS
                              : NBT_HUD_GRAPHICS | 7)
                   : 0;
    }
    bool tick(const nbt_hud_packet &p, uint64_t now) override {
        if (nbt_most_service_poll(now) || !receive()) {
            return false;
        }
        if (!capabilities() || p.frame.kind == NBT_HUD_YIELD) {
            if (deadline_) {
                quiet_ = now + 10000;
            }
            forget();
            return true;
        }
        if (p.frame.kind == NBT_HUD_CLEAR || !nbt_hud_valid(p.frame, now)) {
            if (last_.frame.kind != NBT_HUD_CLEAR) {
                if (deadline_) {
                    quiet_ = now + 10000;
                }
                batch_.count = 0;
                nbt_hud_packet clear = nbt_hud_packet();
                if (bitmap_) {
                    batch_.bitmap(clear, instance_ != 0, shown_);
                } else {
                    batch_.vector(clear.frame, f15_, compact_);
                }
                for (index_ = 0; index_ < batch_.count;) {
                    if (!transmit(batch_.commands[index_], now)) {
                        return false;
                    }
                }
                forget();
            }
            return true;
        }
        if (deadline_) {
            if (now >= deadline_) {
                // A late reply cannot be distinguished from an ACK for
                // the same segment in a new transaction.
                note("no answer to part %u of %u in 800 ms", index_ + 1, batch_.count);
                quiet_ = now + 10000;
                deadline_ = 0;
                index_ = batch_.count = 0;
                last_.frame.kind = NBT_HUD_YIELD;
            }
            return true;
        }
        if (now < quiet_) {
            return true;
        }
        if (index_ == batch_.count) {
            nbt_hud_frame prev = last_.frame, next = p.frame;
            const uint32_t rpm = nbt_hud_number(next);
            if (bitmap_ && next.kind == NBT_HUD_DRIVE && rpm != UINT32_MAX) {
                // Each change sends a whole image: follow the RPM in steps of 50.
                next = nbt_hud_make(NBT_HUD_DRIVE, nbt_hud_time(next), (rpm + 25) / 50 * 50,
                                    next.detail);
            }
            memcpy(prev.time, next.time, sizeof(prev.time));
            if (!memcmp(&prev, &next, sizeof(prev)) &&
                (p.frame.kind != NBT_HUD_IMAGE ||
                 !memcmp(last_.pixels, p.pixels, sizeof(p.pixels)))) {
                return true;
            }
            last_ = p;
            last_.frame = next;
            batch_.count = index_ = 0;
            begun_ = now;
            if (bitmap_) {
                batch_.bitmap(last_, instance_ != 0, shown_);
            } else {
                batch_.vector(p.frame, f15_, compact_);
            }
        }
        if (!transmit(batch_.commands[index_], now)) {
            return false;
        }
        if (index_ == batch_.count && !(sent_ & (sent_ + 1))) { // the 1st, 2nd, 4th, 8th...
            note("picture %u complete: %u commands in %u ms", sent_ + 1, batch_.count,
                 unsigned(now - begun_));
        }
        sent_ += index_ == batch_.count;
        return true;
    }
};
} // namespace
std::unique_ptr<Display> mostDisplay(const char *profile) {
    std::unique_ptr<RingDisplay> driver(new (std::nothrow) RingDisplay(profile));
    if (!driver || !driver->open()) {
        return std::unique_ptr<Display>();
    }
    return std::unique_ptr<Display>(driver.release());
}
} // namespace process
} // namespace nbt
