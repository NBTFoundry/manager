// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_DIAG_STANDSTILL_HPP
#define NBT_DIAG_STANDSTILL_HPP

#include <stddef.h>
#include <stdint.h>

namespace nbt {
namespace diag {

/* Whether the car stands still, for the diagnostics that change it
 * (process/diag_service.cpp). The plugin publishes the speed as car data,
 * `<sequence> {"speedActual":<km/h>}\n` (include/nbt/bridge_hold.h): it asks
 * iDrive for it every second and writes each answer with the next sequence
 * (plugin/phone_runtime.cpp, plugin/car_data.cpp). The file is read again and
 * again, and a 0 counts only when its sequence is new since the read before:
 * a value left by an earlier run or by a plugin gone never is (the file is
 * not removed when the speed is first wanted).
 *
 * Standing still: such a 0 at most kFreshMs ago, and no other speed read
 * since. What is not a speed in between (a torn read, a value iDrive gives
 * as unknown: owners see the speed flicker between "-" and 0 while parked)
 * changes nothing, so the last 0 holds until it is kFreshMs old. Allocation
 * free. */
class Standstill {
public:
    static const uint64_t kFreshMs = 3000, kReadMs = 250;
    Standstill();
    /* Follows car data driving.speedActual in `carDataDir`, from nothing
     * known; false when its path does not fit. */
    bool watch(const char *carDataDir);
    /* read() when kReadMs have passed since the last one. */
    void poll(uint64_t nowMs);
    /* Reads the file twice: two reads that differ are a write in progress,
     * left for the next time. */
    void read(uint64_t nowMs);
    /* One read: `size` bytes of `line`; negative when there is no file. */
    void sample(const char *line, int size, uint64_t nowMs);
    bool still(uint64_t nowMs) const;
    /* For the log: the last line read, escaped ("no file", "changing"),
     * and how old its last new 0 is. */
    void describe(uint64_t nowMs, char *out, size_t size) const;

private:
    char path_[1024], last_[80];
    uint64_t sequence_, zeroMs_, readMs_;
    bool sequenced_, zero_, wasRead_;
};

} // namespace diag
} // namespace nbt

#endif
