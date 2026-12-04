// SPDX-License-Identifier: MPL-2.0
#include "nbt/log/car_id.hpp"

#include "nbt/log.h"
#include "nbt/log/crash_report.hpp"
#include "nbt/log/head_unit.hpp"
#include "nbt/manager_store.h"
#include "nbt/util.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

namespace nbt {
namespace log {

/* The car's random id (state/manager/car-id): 32 lowercase hex digits and a
 * newline. Read, or picked and written the first time; a writer that loses a
 * race reads the winner's. False when there is none to give. */
static bool readCarId(nbt_fs *fs, char out[33]) {
    const int fd = nbt_fs_open(fs, NBT_FS_CAR_ID, "manager", NULL, NBT_FS_READ);
    if (fd < 0) {
        return false;
    }
    char text[34];
    size_t used = 0;
    while (used < sizeof(text)) {
        const ssize_t n = read(fd, text + used, sizeof(text) - used);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            break;
        }
        used += static_cast<size_t>(n);
    }
    close(fd);
    if (used != 33 || text[32] != '\n' || strspn(text, "0123456789abcdef") != 32) {
        return false;
    }
    memcpy(out, text, 32);
    out[32] = 0;
    return true;
}

bool carId(nbt_fs *fs, char out[33]) {
    if (readCarId(fs, out)) {
        return true;
    }
    unsigned char bytes[16];
    char text[34];
    if (nbt_random(bytes, sizeof(bytes)) || nbt_hex(bytes, sizeof(bytes), text, 33)) {
        nbt_logf("crash report: no car id (errno %d)", errno);
        return false;
    }
    text[32] = '\n';
    text[33] = 0;
    if (nbt_fs_replace_text(fs, NBT_FS_CAR_ID_NEXT, NBT_FS_CAR_ID, "manager", text, 33)) {
        nbt_logf("crash report: car id not saved (errno %d)", errno);
    }
    return readCarId(fs, out);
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
