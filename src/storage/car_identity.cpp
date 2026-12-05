// SPDX-License-Identifier: MPL-2.0
#include "nbt/storage/car_identity.hpp"
#include "nbt/log.h"
#include "nbt/util.h"
#include <errno.h>
#include <string.h>
#include <unistd.h>
namespace nbt {
namespace storage {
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

bool carIdentity(nbt_fs *fs, char out[33]) {
    if (readCarId(fs, out)) {
        return true;
    }
    unsigned char bytes[16];
    char text[34];
    if (nbt_random(bytes, sizeof(bytes)) || nbt_hex(bytes, sizeof(bytes), text, 33)) {
        nbt_logf("identity: no car id (errno %d)", errno);
        return false;
    }
    text[32] = '\n';
    text[33] = 0;
    if (nbt_fs_replace_text(fs, NBT_FS_CAR_ID_NEXT, NBT_FS_CAR_ID, "manager", text, 33)) {
        nbt_logf("identity: car id not saved (errno %d)", errno);
    }
    return readCarId(fs, out);
}

} // namespace storage
} // namespace nbt
