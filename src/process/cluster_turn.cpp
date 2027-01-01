// SPDX-License-Identifier: MPL-2.0
#include "nbt/process/cluster_turn.hpp"
#include "nbt/gui/car_data_relay.hpp"
#include "nbt/gui/hmi_hold.hpp"
#include "nbt/hud_wire.h"
#include "nbt/log.h"
#include "nbt/util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

namespace nbt {
namespace process {
namespace {
// After the application's picture went off: the rest of its clearing.
const uint64_t kAfterEndMs = 1000;
// A picture can stand for long (a traffic jam); one that nobody takes off does not stand for good.
const uint64_t kQuietMs = 300000;
// The manager's output answers within a few 100 ms; one that hangs does not stop the guidance.
const uint64_t kAskMs = 1000;
// The terminal sends its answers to iDrive too, those of a cold cluster late.
const uint64_t kEchoMs = 1500;
const unsigned kNotes = 40;

// The terminal's panels, the HUD's and the cluster's, on each kind of cluster.
bool panel(unsigned handle) {
    return handle == 1 || handle == 11 || handle == 16 || handle == 0x17 || handle == 0x26 ||
           handle == 0x2f;
}
} // namespace

ClusterWrite clusterMostWrite(uint8_t fblock, uint8_t inst, uint16_t fkt, const uint8_t *data,
                              size_t size) {
    if (fblock != 0x82 || (inst != 0 && inst != 2) || size < 2) {
        return ClusterOther;
    }
    switch (fkt) {
    case 0x204: // SetVisibility
        return size < 3 || !panel(unsigned(data[0]) << 8 | data[1]) ? ClusterOther
               : data[2]                                            ? ClusterDraws
                                                                    : ClusterEnds;
    case 0x210: // TextareaSetText: the handle, the encoding, the text
        for (size_t i = 3; i < size; i++) {
            if (data[i]) {
                return ClusterDraws;
            }
        }
        return ClusterOther;
    case 0x21d: // polygon, circles, bitmap
    case 0x21e:
    case 0xc05:
    case 0xc09:
        return ClusterDraws;
    default:
        return ClusterOther;
    }
}

ClusterWrite clusterIpWrite(uint16_t service, uint16_t method, const uint8_t *body, size_t size) {
    if (service != 0xb006) {
        return ClusterOther;
    }
    switch (method) {
    case 3: // the guidance's texts, distances and lanes
    case 10:
    case 11:
    case 14:
    case 16:
        return ClusterDraws;
    case 9: // model 33, the guidance's state: 7, 5 and 0 end it
        if (size <= 30 || body[4] != 33) {
            return ClusterOther;
        }
        return !body[30] ? ClusterEnds : body[30] < 5 ? ClusterDraws : ClusterOther;
    default:
        return ClusterOther;
    }
}

ClusterTurn::ClusterTurn()
    : lock_(), app_(""), hold_(), ask_(), drawing_(), open_(false), held_(false), last_(0), end_(0),
      asked_(0), seen_(0), address_(0), notes_(0) {
}

ClusterTurn::~ClusterTurn() {
    stop();
}

bool ClusterTurn::drawingPath(const char *dir, char *out, size_t size) {
    return !gui::appRecordPath(dir, "display", "drawing", out, size);
}

bool ClusterTurn::writeDrawing(const char *path, uint64_t now, unsigned address) {
    char line[48];
    const int n =
        snprintf(line, sizeof(line), "%llu %u\n", static_cast<unsigned long long>(now), address);
    return !gui::shmemWriteLine(path, line, static_cast<size_t>(n));
}

bool ClusterTurn::open(const char *dir, const char *app, const char *suffix) {
    stop();
    core::LockGuard guard(lock_);
    app_ = app;
    open_ = !gui::appRecordPath(dir, app, suffix, hold_, sizeof(hold_)) &&
            !gui::appRecordPath(dir, app, "hudask", ask_, sizeof(ask_)) &&
            drawingPath(dir, drawing_, sizeof(drawing_));
    return open_;
}

void ClusterTurn::stop() {
    core::LockGuard guard(lock_);
    if (held_) {
        (void)unlink(hold_);
    }
    if (asked_) {
        (void)unlink(ask_);
    }
    open_ = held_ = false;
    last_ = end_ = asked_ = seen_ = 0;
}

// Whether the manager's own picture is on the car.
bool ClusterTurn::drawing(uint64_t now) {
    char line[49];
    const int n = gui::shmemReadLine(drawing_, line, sizeof(line) - 1);
    if (n <= 0) {
        return false;
    }
    line[n] = 0;
    char *end = NULL;
    const uint64_t at = strtoull(line, &end, 10);
    if (now > at + 1200) {
        return false; // its process ended without a word
    }
    address_ = static_cast<unsigned>(strtoul(end, NULL, 10));
    seen_ = now;
    return true;
}

void ClusterTurn::put(const char *path, unsigned kind, uint64_t now) {
    const nbt_hud_frame f = nbt_hud_make(static_cast<uint8_t>(kind), now);
    (void)gui::shmemWriteLine(path, reinterpret_cast<const char *>(&f), sizeof(f));
}

void ClusterTurn::release(const char *why) {
    held_ = false;
    end_ = 0;
    (void)unlink(hold_);
    if (notes_ < kNotes) {
        notes_++;
        nbt_logf("host %s: off the cluster (%s)", app_, why);
    }
}

bool ClusterTurn::take(ClusterWrite write, uint64_t now) {
    core::LockGuard guard(lock_);
    if (!open_ || (!held_ && write != ClusterDraws)) {
        return true;
    }
    if (held_) {
        last_ = now;
        end_ = write == ClusterEnds ? now + kAfterEndMs : write == ClusterDraws ? 0 : end_;
        return true;
    }
    if (drawing(now) && (!asked_ || now < asked_ + kAskMs)) {
        if (!asked_) {
            asked_ = now;
            put(ask_, NBT_HUD_CLEAR, now);
        }
        return false;
    }
    put(hold_, NBT_HUD_YIELD, now);
    if (notes_ < kNotes) {
        notes_++;
        nbt_logf("host %s: draws on the cluster%s", app_,
                 !asked_        ? ""
                 : drawing(now) ? "; RPM and gear did not go in time"
                                : "; RPM and gear are off");
    }
    if (asked_) {
        (void)unlink(ask_);
    }
    asked_ = end_ = 0;
    last_ = now;
    held_ = true;
    return true;
}

bool ClusterTurn::may(const nbt_most_wire_message &m, uint64_t now) {
    return take(clusterMostWrite(m.fblock, m.inst, m.fkt, m.data, m.length), now);
}

bool ClusterTurn::shows(uint8_t fblock, uint16_t src, uint16_t dst) {
    uint64_t now = 0;
    if (fblock != 0x82 || nbt_monotonic_ms(&now)) {
        return true;
    }
    core::LockGuard guard(lock_);
    if (!open_) {
        return true;
    }
    if (!drawing(now) && (!seen_ || now > seen_ + kEchoMs)) {
        return true;
    }
    if (address_ && (src == address_ || dst == address_)) {
        return false;
    }
    // From the terminal (a ring node) to iDrive: the copy of an answer to the output.
    return src >= 0x1000 || held_;
}

void ClusterTurn::poll(uint64_t now) {
    core::LockGuard guard(lock_);
    if (!open_) {
        return;
    }
    if (asked_) {
        put(ask_, NBT_HUD_CLEAR, now);
    }
    if (!held_) {
        return;
    }
    if (end_ && now >= end_) {
        release("its picture is off");
    } else if (now > last_ + kQuietMs) {
        release("nothing for 5 minutes");
    } else {
        put(hold_, NBT_HUD_YIELD, now);
    }
}

} // namespace process
} // namespace nbt
