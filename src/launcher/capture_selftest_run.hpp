// SPDX-License-Identifier: MPL-2.0
/* The capture self test's messages and files (capture_selftest.cpp, its only
 * user): what the MOST client sends the shim, and what the shim did with it. */
#ifndef NBT_LAUNCHER_CAPTURE_SELFTEST_RUN_HPP
#define NBT_LAUNCHER_CAPTURE_SELFTEST_RUN_HPP

#include "nbt/capture/control.h"
#include "nbt/capture/diag.h"
#include "nbt/capture/route.h"
#include "nbt/gui/hmi_hold.hpp"

#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

namespace nbt {
namespace launcher {
namespace {

typedef void (*DsiFn)(void *, void *);
typedef int (*BeginFn)(const char *, DsiFn, uint64_t (*)(void), int *);

uint64_t g_now = 10000;
unsigned g_forwarded = 0;

uint64_t clockNow() {
    return g_now;
}
void forwardCounted(void *, void *) {
    ++g_forwarded;
}

enum Key { Knob, Back, Favourite };

/* A knob turn (E5 0x0C46), hard BACK (E5 0x0C47) or favourite key 1 (centre
 * stack 0x15 0x0C02) as the MOST server delivers it. */
void buildStream(unsigned char buf[64], nbt_dsi_c_stream &s, Key key, uint8_t held) {
    const bool back = key != Knob;
    memset(buf, 0, 64);
    buf[8] = 0x01;
    buf[11] = 0x80;
    unsigned char *m = buf + 16;
    m[4] = 2;
    m[8] = 1;
    m[16] = key == Favourite ? NBT_CAPTURE_FBLOCK_CENTER_STACK : 0xE5;
    m[17] = key == Favourite ? 0x01 : 0x03;
    m[18] = key == Favourite ? 0x02 : (back ? 0x47 : 0x46);
    m[19] = 0x0C;
    m[20] = 0x0C;
    m[28] = back ? 7 : 5;
    if (key == Favourite) {
        m[32] = held;
    } else if (back) {
        m[32 + 1] = held;
    } else {
        m[32 + 2] = 1;
    }
    memset(&s, 0, sizeof(s));
    s.capacity = 64;
    s.populated = back ? 55 : 53;
    s.buffer = buf;
}

/* ConnectionMaster's connection table (0x03 0xC03): `data`, its two position
 * bytes and its rows. */
void buildTable(unsigned char buf[64], nbt_dsi_c_stream &s, const unsigned char *data,
                unsigned char length) {
    memset(buf, 0, 64);
    buf[8] = 0x01;
    buf[11] = 0x80;
    unsigned char *m = buf + 16;
    m[4] = 2;
    m[8] = 1;
    m[16] = NBT_CAPTURE_FBLOCK_CONNECTION_MASTER;
    m[18] = 0x03;
    m[19] = 0x0C;
    m[20] = 0x0C;
    m[28] = length;
    memcpy(m + 32, data, length);
    memset(&s, 0, sizeof(s));
    s.capacity = 64;
    s.populated = 48u + length;
    s.buffer = buf;
}

class Run {
public:
    Run(DsiFn dsi, const char *dir, char *detail, size_t size)
        : dsi_(dsi), detail_(detail), size_(size), cursor_(0), seen_(0), step_(0) {
        snprintf(control_, sizeof(control_), "%s/capture-selftest.control", dir);
        snprintf(live_, sizeof(live_), "%s/capture-selftest.live", dir);
        snprintf(diag_, sizeof(diag_), "%s/capture-selftest.diag", dir);
        snprintf(route_, sizeof(route_), "%s/capture-selftest.route", dir);
        snprintf(table_, sizeof(table_), "%s/capture-selftest.table", dir);
        memset(most_, 0, sizeof(most_));
        memcpy(most_ + 0x20, "MOSTSubSystem.DSYSMOSTServer", 29);
        memset(other_, 0, sizeof(other_));
        memcpy(other_ + 0x20, "OtherService.Server", 20);
    }
    bool control(uint8_t state, uint64_t generation, int32_t pid) {
        nbt_capture_control ctrl;
        nbt_capture_control_init(&ctrl, pid, 11u, generation, NULL);
        ctrl.state = state;
        ctrl.watchdog_ms = NBT_CAPTURE_DEFAULT_WATCHDOG_MS; // as the GUI's CaptureLink::sync
        ctrl.escape_enabled = 1u;
        g_now += NBT_CAPTURE_CACHE_MS; // the shim re-reads after its cache window
        return nbt_capture_control_write(control_, &ctrl) == 0 || fail("control write");
    }
    bool beat(pid_t pid) {
        return gui::holdLivenessWrite(live_, pid, g_now) == 0 || fail("heartbeat write");
    }
    /* The audio connection its holder `pid` asks iDrive not to see; 0: no note. */
    bool route(int32_t pid) {
        char text[40];
        (void)unlink(route_);
        if (!pid) {
            return true;
        }
        const int length = nbt_capture_route_format(pid, 0x1d0, text, sizeof(text));
        const int fd = length > 0 ? open(route_, O_WRONLY | O_CREAT | O_EXCL, 0600) : -1;
        const bool written = fd >= 0 && write(fd, text, static_cast<size_t>(length)) == length;
        if (fd >= 0) {
            close(fd);
        }
        return written || fail("route note write");
    }
    /* Sends the connection table with the phone's reference channel 0x1c1 and
     * the media connection 0x1d0, whole or that row alone: `rows` it must have
     * when forwarded (0: held). */
    bool table(const char *what, bool rowAlone, unsigned rows, uint8_t kind) {
        unsigned char buf[64];
        nbt_dsi_c_stream s;
        static const unsigned char kWhole[] = {0, 0, 0x01, 0xC1, 0x00, 0x01, 0xD0, 0x00};
        static const unsigned char kRow[] = {2, 0, 0x01, 0xD0, 0x00};
        buildTable(buf, s, rowAlone ? kRow : kWhole, rowAlone ? sizeof(kRow) : sizeof(kWhole));
        const unsigned char sent = buf[16 + 28];
        if (!send(what, s, true, rows != 0, kind)) {
            return false;
        }
        const unsigned char expected =
            rows ? static_cast<unsigned char>(rowAlone ? sent : 2u + 3u * rows) : sent;
        if (buf[16 + 28] != expected) {
            snprintf(detail_, size_, "step %u (%s): table data %u bytes, expected %u", step_, what,
                     buf[16 + 28], expected);
            return false;
        }
        return true;
    }
    /* Sends the table of 0x1c1 and up to two more connections: `reads` is what
     * iDrive must get in their place (NULL: held; the observer build forwards
     * it as it is). */
    bool told(const char *what, const uint16_t sent[2], const uint16_t *reads, bool observer) {
        unsigned char data[11] = {0, 0, 0x01, 0xC1, 0x00}, want[11] = {0, 0, 0x01, 0xC1, 0x00};
        const unsigned char length = tableRows(data, sent);
        const unsigned char left = tableRows(want, observer || !reads ? sent : reads);
        unsigned char buf[64];
        nbt_dsi_c_stream s;
        buildTable(buf, s, data, length);
        if (!send(what, s, true, observer || reads, 0xff)) {
            return false;
        }
        if (buf[16 + 28] == left && !memcmp(buf + 48, want, left)) {
            return true;
        }
        snprintf(detail_, size_, "step %u (%s): the table iDrive reads is another", step_, what);
        return false;
    }
    /* The table as it came, the hidden row too, published for that row's holder. */
    bool published(const char *what) {
        static const char kWhole[] = "NBTTABLE1 1c1 1d0\n";
        char text[NBT_CAPTURE_TABLE_TEXT_MAX];
        const int fd = open(table_, O_RDONLY);
        const ssize_t n = fd >= 0 ? read(fd, text, sizeof(text)) : -1;
        if (fd >= 0) {
            close(fd);
        }
        if (n == static_cast<ssize_t>(sizeof(kWhole) - 1) &&
            !memcmp(text, kWhole, sizeof(kWhole) - 1)) {
            return true;
        }
        snprintf(detail_, size_, "step %u (%s): the table not published", step_, what);
        return false;
    }
    /* Sends one message; checks forwarding and the newest diagnostic kind (0: none). */
    bool expect(const char *what, Key key, uint8_t held, bool fromMost, bool forwarded,
                uint8_t kind) {
        unsigned char buf[64];
        nbt_dsi_c_stream s;
        buildStream(buf, s, key, held);
        return send(what, s, fromMost, forwarded, kind);
    }
    bool send(const char *what, nbt_dsi_c_stream &s, bool fromMost, bool forwarded, uint8_t kind) {
        ++step_;
        const unsigned before = g_forwarded;
        dsi_(fromMost ? most_ : other_, &s);
        const bool sent = g_forwarded == before + 1;
        Records records = {0, 0};
        nbt_capture_diag_shm snap;
        const bool readable = nbt_capture_diag_read(diag_, &snap) == 0;
        if (readable) {
            uint32_t missed = 0;
            nbt_capture_diag_drain(&snap, &cursor_, &missed, &Run::sink, &records);
        }
        const uint8_t last = records.last;
        seen_ = records.seen;
        if (sent != forwarded || (kind != 0xff && last != kind)) {
            char got[24];
            snprintf(got, sizeof(got), readable ? "record %u" : "no records", last);
            snprintf(detail_, size_, "step %u (%s): %s, %s; expected %s, record %u", step_, what,
                     sent ? "forwarded" : "held", got, forwarded ? "forwarded" : "held", kind);
            return false;
        }
        return true;
    }
    /* Whether the last message's step also recorded `kind`. */
    bool saw(uint8_t kind, const char *what) {
        if (seen_ & (1u << kind)) {
            return true;
        }
        snprintf(detail_, size_, "step %u (%s): no record %u", step_, what, kind);
        return false;
    }
    bool fail(const char *what) {
        snprintf(detail_, size_, "%s failed", what);
        return false;
    }
    void cleanup() {
        (void)unlink(control_);
        (void)unlink(live_);
        (void)unlink(diag_);
        (void)unlink(route_);
        (void)unlink(table_);
    }

private:
    static unsigned char tableRows(unsigned char data[11], const uint16_t rows[2]) {
        unsigned char length = 5;
        for (size_t i = 0; i < 2 && rows[i]; ++i) {
            data[length++] = static_cast<unsigned char>(rows[i] >> 8);
            data[length++] = static_cast<unsigned char>(rows[i]);
            data[length++] = 0;
        }
        return length;
    }
    struct Records {
        uint8_t last;
        uint32_t seen;
    };
    static void sink(const nbt_capture_diag_slot *slot, void *user) {
        Records *records = static_cast<Records *>(user);
        if (slot->kind != NBT_CAPTURE_DIAG_INIT && slot->kind < 32) {
            records->last = slot->kind;
            records->seen |= 1u << slot->kind;
        }
    }
    DsiFn dsi_;
    char *detail_;
    size_t size_;
    uint32_t cursor_;
    uint32_t seen_;
    unsigned step_;
    char control_[300], live_[300], diag_[300], route_[300], table_[300];
    unsigned char most_[0xE0], other_[0xE0];
};

} // namespace
} // namespace launcher
} // namespace nbt
#endif
