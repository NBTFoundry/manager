// SPDX-License-Identifier: MPL-2.0
/* manager/speedlock-bypass, read: whether the iDrive plugin disables
 * CRhmiSpeedlockServer (nbt/manager_settings.h; SET manager speedlock_bypass). */
#include "nbt/manager_settings.h"

#include <errno.h>
#include <string.h>
#include <unistd.h>

extern "C" {

int nbt_manager_speedlock_bypass(nbt_fs *fs) {
    const int fd =
        fs ? nbt_fs_open(fs, NBT_FS_MANAGER_SPEEDLOCK_BYPASS, "manager", NULL, NBT_FS_READ) : -1;
    if (fd < 0) {
        return 0;
    }
    char text[16];
    ssize_t n;
    do {
        n = read(fd, text, sizeof(text) - 1);
    } while (n < 0 && errno == EINTR);
    close(fd);
    static const char kOn[] = "on\n";
    return n == static_cast<ssize_t>(sizeof(kOn) - 1) && !memcmp(text, kOn, sizeof(kOn) - 1) ? 1
                                                                                             : 0;
}

} // extern "C"
