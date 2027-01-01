// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_PROCESS_DISPLAY_NOTES_HPP
#define NBT_PROCESS_DISPLAY_NOTES_HPP

#include "nbt/log.h"
#include "nbt/most_wire.h"

#include <stdarg.h>
#include <stdio.h>

namespace nbt {
namespace process {

// For the debug log: what the car's terminal offers and answers.
class TerminalNotes {
    enum { kNotes = 60 };
    unsigned notes_, terminals_;

public:
    TerminalNotes() : notes_(0), terminals_(0) {
    }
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
    void noteTerminals(const nbt_most_wire_entry *entries, long count, unsigned instance) {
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
                 instance);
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
};

} // namespace process
} // namespace nbt

#endif
