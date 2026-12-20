// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_MOST_VOLUME_HPP
#define NBT_MOST_VOLUME_HPP

#include "nbt/most_input.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace nbt {
namespace most {

/* Car master volume indicator: MOST AudioMaster (FBlock 0x20) fkt 0x0C08
 * (VisibleVolumeIndicator), op Status (0x0C), 5-byte payload `01 00 LEVEL MIN
 * MAX`, MIN the floor of the source heard (docs/head-unit-interfaces.md).
 * Repeats within kDupMs are suppressed; returns percent 0..100. After a level,
 * floorChanged() and resend() compare it with the level before. */
class VolumeLevel {
public:
    enum { kFBlock = 0x20, kFkt = 0xC08, kOpStatus = 0x0C, kDupMs = 40 };

    VolumeLevel()
        : hasLast_(false), floorChanged_(false), resend_(false), lastLevel_(0), lastFloor_(0),
          lastMax_(0), lastMs_(0) {
    }

    bool feed(unsigned fblock, unsigned fkt, unsigned op, const uint8_t *data, size_t length,
              uint64_t nowMs, int &percent) {
        if (fblock != kFBlock || fkt != kFkt || op != kOpStatus || !data || length < 5) {
            return false;
        }
        const unsigned level = data[2];
        const unsigned floor = data[3];
        const unsigned max = data[4];
        if (max == 0 || level > max) {
            return false;
        }
        const bool same = hasLast_ && level == lastLevel_ && floor == lastFloor_ && max == lastMax_;
        if (same && nowMs >= lastMs_ && nowMs - lastMs_ < static_cast<uint64_t>(kDupMs)) {
            return false;
        }
        floorChanged_ = hasLast_ && floor != lastFloor_;
        resend_ = same;
        hasLast_ = true;
        lastLevel_ = level;
        lastFloor_ = floor;
        lastMax_ = max;
        lastMs_ = nowMs;
        const unsigned pct = level * 100u / max;
        percent = static_cast<int>(pct > 100u ? 100u : pct);
        return true;
    }

    void reset() {
        hasLast_ = floorChanged_ = resend_ = false;
    }
    /* The last level's floor differs from the one before: another source's volume. */
    bool floorChanged() const {
        return floorChanged_;
    }
    /* The last level repeats the one before (level, floor, maximum), later than kDupMs. */
    bool resend() const {
        return resend_;
    }

private:
    bool hasLast_;
    bool floorChanged_;
    bool resend_;
    unsigned lastLevel_;
    unsigned lastFloor_;
    unsigned lastMax_;
    uint64_t lastMs_;
};

/* What came with each volume level (crash-intake #38: the manager's volume bar
 * showed twice at every navigation announcement). iDrive sends the visible
 * volume as the driver turns the knob or presses a volume key, and also when
 * another source becomes the one heard - a navigation prompt, a call, an
 * application's sound - and again when it ends: its floor (MIN) then changes
 * (0 for the radio, 25 for prompts, calls and the browser source), and
 * ConnectionMaster's table (FBlock 0x03, fkt 0xC03) changes about 70 ms after
 * the level (docs/head-unit-interfaces.md). The steering wheel's volume key is
 * MFL FBlock 0x15 fkt 0x401 (the console's 0xC01, same shape), Status `00 00
 * KK 01`, KK non-zero while pressed; its level follows about 6 ms after (NBT-AAD's
 * capture). This keeps the facts; the volume OSD decides (gui/volume_osd.hpp). */
class VolumeWatch {
public:
    enum {
        kKeyFBlock = 0x15,
        kKeyFkt = 0x401,
        kConsoleKeyFkt = 0xC01,
        kTableFBlock = 0x03,
        kTableFkt = 0xC03,
        kTableMax = 32
    };

    VolumeWatch() : level_(), tableLength_(0) {
        memset(&state_, 0, sizeof(state_));
        memset(table_, 0, sizeof(table_));
    }

    /* Each MOST message; true when it brought a new level (state() holds it). */
    bool feed(unsigned fblock, unsigned fkt, unsigned op, const uint8_t *data, size_t length,
              uint64_t nowMs) {
        if (op != VolumeLevel::kOpStatus || !data) {
            return false;
        }
        if (fblock == kKeyFBlock && (fkt == kKeyFkt || fkt == kConsoleKeyFkt)) {
            if (length >= 3 && data[2]) {
                state_.key_ms = nowMs;
            }
            return false;
        }
        if (fblock == kTableFBlock && fkt == kTableFkt) {
            const size_t n = length < sizeof(table_) ? length : sizeof(table_);
            if (!state_.source_ms || n != tableLength_ || memcmp(table_, data, n)) {
                memcpy(table_, data, n);
                tableLength_ = n;
                state_.source_ms = nowMs;
            }
            return false;
        }
        int pct = 0;
        if (!level_.feed(fblock, fkt, op, data, length, nowMs, pct)) {
            return false;
        }
        state_.percent = pct;
        ++state_.sequence;
        state_.level_ms = nowMs;
        state_.other_source = level_.floorChanged() ? 1 : 0;
        state_.resend = level_.resend() ? 1 : 0;
        return true;
    }

    const nbt_most_volume &state() const {
        return state_;
    }
    /* MOST detached: the next level is compared with none; times are kept. */
    void reset() {
        level_.reset();
    }

private:
    VolumeLevel level_;
    nbt_most_volume state_;
    uint8_t table_[kTableMax];
    size_t tableLength_;
};

} // namespace most
} // namespace nbt

#endif
