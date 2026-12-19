// SPDX-License-Identifier: MPL-2.0
/* manager/shortcuts, read: the applications iDrive's App shortcut entries
 * open (nbt/manager_settings.h; written by SET manager shortcut<n>), and
 * manager/shortcut-names, what the entries are named after. Applying them also
 * applies manager/main-menu, App Manager's place (nbt/model/main_menu.hpp). */
#include "nbt/log.h"
#include "nbt/manager_settings.h"
#include "nbt/model/plugin_texts.hpp"
#include "nbt/util.h"

#include <errno.h>
#include <string.h>
#include <unistd.h>

namespace {

int load(nbt_fs *fs, nbt_fs_path_kind kind, char apps[NBT_SHORTCUTS][NBT_ID_MAX + 1]) {
    for (unsigned i = 0; i < NBT_SHORTCUTS; ++i) {
        apps[i][0] = 0;
    }
    const int fd = nbt_fs_open(fs, kind, "manager", NULL, NBT_FS_READ);
    if (fd < 0) {
        return errno == ENOENT ? 0 : -1;
    }
    char text[NBT_SHORTCUTS * (NBT_ID_MAX + 1) + 1];
    ssize_t n;
    do {
        n = read(fd, text, sizeof(text));
    } while (n < 0 && errno == EINTR);
    close(fd);
    if (n < 0) {
        return -1;
    }
    // One line per entry; anything malformed counts as no application.
    size_t at = 0;
    for (unsigned i = 0; i < NBT_SHORTCUTS && at < static_cast<size_t>(n); ++i) {
        const char *end =
            static_cast<const char *>(memchr(text + at, '\n', static_cast<size_t>(n) - at));
        if (!end) {
            break;
        }
        const size_t length = static_cast<size_t>(end - (text + at));
        if (length && length <= NBT_ID_MAX) {
            memcpy(apps[i], text + at, length);
            apps[i][length] = 0;
            if (!nbt_token_valid(apps[i], NBT_ID_MAX, 0)) {
                apps[i][0] = 0;
            }
        }
        at += length + 1;
    }
    return 0;
}

/* Replaces `kind` through `next`, one line per entry, then syncs the folder. */
int store(nbt_fs *fs, nbt_fs_path_kind next, nbt_fs_path_kind kind,
          const char apps[NBT_SHORTCUTS][NBT_ID_MAX + 1]) {
    char text[NBT_SHORTCUTS * (NBT_ID_MAX + 1) + 1];
    size_t n = 0;
    for (unsigned i = 0; i < NBT_SHORTCUTS; ++i) {
        const size_t length = strlen(apps[i]);
        memcpy(text + n, apps[i], length);
        n += length;
        text[n++] = '\n';
    }
    if (nbt_fs_unlink(fs, next, "manager", NULL) && errno != ENOENT) {
        return -1;
    }
    const int fd = nbt_fs_open(fs, next, "manager", NULL, NBT_FS_CREATE);
    if (fd < 0) {
        return -1;
    }
    ssize_t w;
    do {
        w = write(fd, text, n);
    } while (w < 0 && errno == EINTR);
    const bool written = w == static_cast<ssize_t>(n) && !fsync(fd);
    if (close(fd) || !written) {
        return -1;
    }
    if (nbt_fs_rename(fs, next, kind, "manager", NULL)) {
        (void)nbt_fs_unlink(fs, next, "manager", NULL);
        return -1;
    }
    const int sync = nbt_fs_open(fs, NBT_FS_SYNC, "manager", NULL, NBT_FS_OPEN_LOCK);
    const bool synced = sync >= 0 && !fsync(sync);
    if (sync >= 0) {
        close(sync);
    }
    return synced ? 0 : -1;
}

/* manager/main-menu-applied follows manager/main-menu: "on\n" or absent. */
int applyMainMenu(nbt_fs *fs) {
    if (!nbt_manager_main_menu(fs)) {
        return nbt_fs_unlink(fs, NBT_FS_MANAGER_MAIN_MENU_APPLIED, "manager", NULL) &&
                       errno != ENOENT
                   ? -1
                   : 0;
    }
    if (nbt_fs_unlink(fs, NBT_FS_MANAGER_MAIN_MENU_APPLIED_NEXT, "manager", NULL) &&
        errno != ENOENT) {
        return -1;
    }
    const int fd =
        nbt_fs_open(fs, NBT_FS_MANAGER_MAIN_MENU_APPLIED_NEXT, "manager", NULL, NBT_FS_CREATE);
    if (fd < 0) {
        return -1;
    }
    ssize_t w;
    do {
        w = write(fd, "on\n", 3);
    } while (w < 0 && errno == EINTR);
    const bool written = w == 3 && !fsync(fd);
    if (close(fd) || !written ||
        nbt_fs_rename(fs, NBT_FS_MANAGER_MAIN_MENU_APPLIED_NEXT, NBT_FS_MANAGER_MAIN_MENU_APPLIED,
                      "manager", NULL)) {
        (void)nbt_fs_unlink(fs, NBT_FS_MANAGER_MAIN_MENU_APPLIED_NEXT, "manager", NULL);
        return -1;
    }
    return 0;
}

} // namespace

extern "C" {

int nbt_manager_shortcuts_load(nbt_fs *fs, char apps[NBT_SHORTCUTS][NBT_ID_MAX + 1]) {
    return load(fs, NBT_FS_MANAGER_SHORTCUTS, apps);
}

int nbt_manager_shortcut_names_load(nbt_fs *fs, char apps[NBT_SHORTCUTS][NBT_ID_MAX + 1]) {
    return load(fs, NBT_FS_MANAGER_SHORTCUT_NAMES, apps);
}

int nbt_manager_shortcut_names_apply(nbt_fs *fs) {
    char apps[NBT_SHORTCUTS][NBT_ID_MAX + 1];
    if (load(fs, NBT_FS_MANAGER_SHORTCUTS, apps) || applyMainMenu(fs)) {
        return -1;
    }
    return store(fs, NBT_FS_MANAGER_SHORTCUT_NAMES_NEXT, NBT_FS_MANAGER_SHORTCUT_NAMES, apps);
}

int nbt_manager_shortcuts_store(nbt_fs *fs, const char apps[NBT_SHORTCUTS][NBT_ID_MAX + 1]) {
    for (unsigned i = 0; i < NBT_SHORTCUTS; ++i) {
        bool valid =
            !apps[i][0] || (nbt_token_valid(apps[i], NBT_ID_MAX, 0) && strcmp(apps[i], "manager"));
        for (unsigned j = 0; valid && j < i; ++j) {
            valid = !apps[i][0] || strcmp(apps[i], apps[j]);
        }
        if (!valid) {
            errno = EINVAL;
            return -1;
        }
    }
    return store(fs, NBT_FS_MANAGER_SHORTCUTS_NEXT, NBT_FS_MANAGER_SHORTCUTS, apps);
}

int nbt_manager_shortcut_names_pending(nbt_fs *fs) {
    char apps[NBT_SHORTCUTS][NBT_ID_MAX + 1], names[NBT_SHORTCUTS][NBT_ID_MAX + 1];
    if (nbt_manager_main_menu(fs) != nbt_manager_main_menu_applied(fs)) {
        return 1;
    }
    if (load(fs, NBT_FS_MANAGER_SHORTCUTS, apps) ||
        load(fs, NBT_FS_MANAGER_SHORTCUT_NAMES, names)) {
        return 0;
    }
    for (unsigned i = 0; i < NBT_SHORTCUTS; ++i) {
        if (strcmp(apps[i], names[i])) {
            return 1;
        }
    }
    return 0;
}

size_t nbt_manager_shortcut_texts(nbt_fs *fs, unsigned char *out, size_t size) {
    char apps[NBT_SHORTCUTS][NBT_ID_MAX + 1];
    if (load(fs, NBT_FS_MANAGER_SHORTCUT_NAMES, apps) ||
        !(apps[0][0] || apps[1][0] || apps[2][0])) { // none applied: the release's
        return 0;
    }
    const size_t used = nbt::model::pluginTexts(apps, out, size);
    if (!used || !nbt::model::pluginTextsValid(out, used)) {
        nbt_logf("App shortcut names: the text database failed its check; the release's kept");
        return 0;
    }
    return used;
}

} // extern "C"
