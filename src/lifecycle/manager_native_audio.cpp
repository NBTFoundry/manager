// SPDX-License-Identifier: MPL-2.0
/* The one-word setting files, read: manager/native-audio, the audio
 * connection applications' sound uses, manager/motion, the Animations
 * setting, and manager/main-menu with its applied copy (nbt/manager_settings.h;
 * written by SET manager <key>). */
#include "nbt/manager_settings.h"

#include <errno.h>
#include <string.h>
#include <unistd.h>

namespace {

/* Whether the file holds exactly `word` and a newline. */
bool holds(nbt_fs *fs, nbt_fs_path_kind kind, const char *word) {
    const int fd = fs ? nbt_fs_open(fs, kind, "manager", NULL, NBT_FS_READ) : -1;
    if (fd < 0) {
        return false;
    }
    char text[32];
    ssize_t n;
    do {
        n = read(fd, text, sizeof(text) - 1);
    } while (n < 0 && errno == EINTR);
    close(fd);
    const size_t length = strlen(word);
    return n == static_cast<ssize_t>(length + 1) && !memcmp(text, word, length) &&
           text[length] == '\n';
}

} // namespace

extern "C" {

// Anything but the exact word keeps the default.
int nbt_manager_native_audio(nbt_fs *fs) {
    return holds(fs, NBT_FS_MANAGER_NATIVE_AUDIO, "media") ? 1 : 0;
}

int nbt_manager_motion(nbt_fs *fs) {
    return holds(fs, NBT_FS_MANAGER_MOTION, "off") ? 0 : 1;
}

int nbt_manager_main_menu(nbt_fs *fs) {
    return holds(fs, NBT_FS_MANAGER_MAIN_MENU, "on") ? 1 : 0;
}

int nbt_manager_main_menu_applied(nbt_fs *fs) {
    return holds(fs, NBT_FS_MANAGER_MAIN_MENU_APPLIED, "on") ? 1 : 0;
}

} // extern "C"
