// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_KOMBI_CONDITIONS_HPP
#define NBT_KOMBI_CONDITIONS_HPP
#include "nbt/gui/phone_wake.hpp"
#include "nbt/kombi/navigation.hpp"
#include <stdint.h>
#include <string.h>

namespace nbt {
namespace kombi {
// Plugin side. Never renew a stale speed or navigation sample when an
// unrelated property changes. Only the decision leaves this structure.
struct Conditions {
    unsigned values[4];
    uint64_t stamps[4];
    bool update(const char *name, const char *json, uint64_t now) {
        const char *names[] = {"driving.speedActual", "driving.gear", "sensors.PDCStatus",
                               "navigation.guidanceStatus"};
        for (unsigned i = 0; i < 4; ++i) {
            if (strcmp(name, names[i])) {
                continue;
            }
            if (i == 3) {
                const int status = navigationStatus(json);
                stamps[i] = status >= 0 ? now : 0;
                values[i] = status > 0;
            } else {
                stamps[i] =
                    gui::phoneCarValue(json, strchr(names[i], '.') + 1, values[i]) ? now : 0;
            }
            return true;
        }
        return false;
    }
    const char *decision(uint64_t &oldest) const {
        const uint64_t now = oldest;
        for (unsigned i = 0; i < 4; ++i) {
            if (!stamps[i] || stamps[i] > now || now - stamps[i] > 3000u) {
                return "unknown";
            }
            if (stamps[i] < oldest) {
                oldest = stamps[i];
            }
        }
        if (values[3]) {
            return "navigation";
        }
        if (values[2] || values[1] == 2) {
            return "parking";
        }
        // CDS gears 5..12 are forward gears, including a stop in Drive.
        // Never infer Drive from speed alone or an unrecognised gear.
        if (values[1] >= 5 && values[1] <= 12) {
            return "driving";
        }
        if (values[1] != 1 && values[1] != 3) {
            return "unknown";
        }
        return !values[0] && values[1] == 3 ? "parked" : "leaving";
    }
};
} // namespace kombi
} // namespace nbt
#endif
