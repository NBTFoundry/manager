// SPDX-License-Identifier: MPL-2.0
#include "nbt/log/car_id.hpp"

#include "nbt/log.h"
#include "nbt/log/crash_report.hpp"
#include "nbt/log/head_unit.hpp"
#include "nbt/manager_store.h"
#include "nbt/storage/car_identity.hpp"
#include "nbt/util.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

namespace nbt {
namespace log {

bool carId(nbt_fs *fs, char out[33]) {
    return storage::carIdentity(fs, out);
}

const char *headerTail(nbt_fs *fs, const char *app, char *out, size_t size) {
    size_t used = 0;
    out[0] = 0;
    nbt_manager_state state;
    if (strcmp(app, "manager") && !nbt_manager_store_inspect(fs, &state)) {
        char version[49];
        sequenceVersion(state.active.sequence, version, sizeof(version));
        const int n = snprintf(out, size, "NBT Manager: %s (sequence %llu)\n", version,
                               static_cast<unsigned long long>(state.active.sequence));
        used = n > 0 && static_cast<size_t>(n) < size ? static_cast<size_t>(n) : 0;
        out[used] = 0;
    }
    char firmware[kFirmwareMax + 1];
    if (firmwareVersion(firmware)) {
        const int n = snprintf(out + used, size - used, "Firmware: %s\n", firmware);
        used = n > 0 && static_cast<size_t>(n) < size - used ? used + static_cast<size_t>(n) : used;
        out[used] = 0;
    }
    char car[33];
    if (carId(fs, car)) {
        const int n = snprintf(out + used, size - used, "Car ID: %s\n", car);
        if (n < 0 || static_cast<size_t>(n) >= size - used) {
            out[used] = 0;
        }
    }
    return out;
}

} // namespace log
} // namespace nbt
