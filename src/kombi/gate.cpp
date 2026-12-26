// SPDX-License-Identifier: MPL-2.0
#include "nbt/kombi/gate.hpp"
#include "nbt/bridge_hold.h"
#include "nbt/gui/car_data_relay.hpp"
#include "nbt/gui/hmi_hold.hpp"
#include <string.h>
namespace nbt {
namespace kombi {
Gate::Gate(const char *dir) : path_(), since_(timeMs()) {
    if (gui::appRecordPath(dir, "manager", "kstate", path_, sizeof(path_))) {
        path_[0] = 0;
    }
}
Vehicle Gate::parse(const char *line, size_t size, uint64_t now, uint64_t since) {
    uint64_t oldest = 0;
    char text[NBT_CDS_VALUE_MAX + 1];
    if (!now || !since || !line || size > 64 || nbt_cds_value_parse(line, size, &oldest, text) ||
        oldest < since || oldest > now || now - oldest > NBT_HOLD_FRESH_MS) {
        return Vehicle::Unknown;
    }
    if (!strcmp(text, "parked")) {
        return Vehicle::Parked;
    }
    if (!strcmp(text, "driving")) {
        return Vehicle::Driving;
    }
    if (!strcmp(text, "leaving")) {
        return Vehicle::LeavingPark;
    }
    if (!strcmp(text, "navigation")) {
        return Vehicle::FactoryNavigation;
    }
    if (!strcmp(text, "parking")) {
        return Vehicle::ParkingView;
    }
    return Vehicle::Unknown;
}
Vehicle Gate::read() {
    char line[65];
    const int n = path_[0] ? gui::shmemReadLine(path_, line, sizeof(line)) : -1;
    return n > 0 ? parse(line, static_cast<size_t>(n), timeMs(), since_) : Vehicle::Unknown;
}
} // namespace kombi
} // namespace nbt
