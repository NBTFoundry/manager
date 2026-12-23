// SPDX-License-Identifier: MPL-2.0
#include "nbt/lifecycle/manager_settings.hpp"

#include "nbt/controller_config.h"
#include "nbt/manager_settings.h"
#include "nbt/model/language.hpp"
#include "nbt/model/theme.hpp"
#include "nbt/storage/phone_store.hpp"
#include "nbt/util.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <unistd.h>
#include <utility>

namespace nbt {
namespace lifecycle {
namespace {

const char *const kDeclarations[] = {
    "debug_log|Debug log|off|off,on",
    "invert|Invert knob|off|off,on",
    "release|Hand back controller|off|off,on",
    "native_audio|Native audio|interrupt|interrupt,media",
    "theme|Theme|auto|auto,bmw,mini,supra",
    "motion|Animations|on|off,on",
    "hud|HUD / KOMBI|off|off,6wa,6wb,6wb-nbt,j29,g30",
    "hud_layout|6WA|f20|f20,f15,f30",
    "phone_open|Open from phone|on|off,on",
};

int barrier(nbt_fs *fs) {
    int fd = nbt_fs_open(fs, NBT_FS_SYNC, "manager", NULL, NBT_FS_OPEN_LOCK);
    if (fd < 0) {
        return -1;
    }
    if (fsync(fd)) {
        const int saved = errno;
        close(fd);
        errno = saved;
        return -1;
    }
    if (close(fd)) {
        return -1;
    }
#ifndef __QNX__
    {
        char path[NBT_PATH_MAX];
        if (nbt_fs_path(fs, NBT_FS_SETUP_MANAGER_DIR, "manager", NULL, path, sizeof(path))) {
            return -1;
        }
        fd = open(path, O_RDONLY);
        if (fd < 0) {
            return -1;
        }
        if (fsync(fd)) {
            const int saved = errno;
            close(fd);
            errno = saved;
            return -1;
        }
        if (close(fd)) {
            return -1;
        }
    }
#endif
    return 0;
}

int declare(nbt_settings *settings) {
    memset(settings, 0, sizeof(*settings));
    for (size_t i = 0; i < sizeof(kDeclarations) / sizeof(kDeclarations[0]); ++i) {
        if (nbt_settings_add(settings, kDeclarations[i])) {
            errno = EINVAL;
            return -1;
        }
    }
    return nbt_settings_add(settings, managerConnectionDeclaration());
}

const char *const kOnOff[] = {"off", "on"};
void setValue(nbt_settings *settings, const char *key, const char *value) {
    const int index = nbt_settings_find(settings, key);
    if (index >= 0) {
        strcpy(settings->items[index].value, value);
    }
}

int debugLog(nbt_fs *fs, int on) {
    if (on) {
        const int fd = nbt_fs_open(fs, NBT_FS_MANAGER_LOG, "manager", NULL, NBT_FS_CREATE);
        if (fd < 0) {
            if (errno != EEXIST || nbt_fs_exists(fs, NBT_FS_MANAGER_LOG, "manager", NULL) != 1) {
                return -1;
            }
        } else if (fsync(fd)) {
            const int saved = errno;
            close(fd);
            errno = saved;
            return -1;
        } else if (close(fd)) {
            return -1;
        }
    } else if (nbt_fs_rename(fs, NBT_FS_MANAGER_LOG, NBT_FS_MANAGER_LOG_OLD, "manager", NULL) &&
               errno != ENOENT) {
        return -1;
    }
    return barrier(fs);
}

/* Writes `text` to `next`, synced, and renames it over `kind`. */
int replace(nbt_fs *fs, nbt_fs_path_kind next, nbt_fs_path_kind kind, const char *text, size_t n) {
    size_t done = 0;
    int result = 0;
    if (nbt_fs_unlink(fs, next, "manager", NULL) && errno != ENOENT) {
        return -1;
    }
    const int fd = nbt_fs_open(fs, next, "manager", NULL, NBT_FS_CREATE);
    if (fd < 0) {
        return -1;
    }
    while (done < n && !result) {
        const ssize_t w = write(fd, text + done, n - done);
        if (w < 0 && errno == EINTR) {
            continue;
        }
        if (w <= 0) {
            result = -1;
        } else {
            done += (size_t)w;
        }
    }
    if (!result && fsync(fd)) {
        result = -1;
    }
    if (close(fd)) {
        result = -1;
    }
    if (result || nbt_fs_rename(fs, next, kind, "manager", NULL) || barrier(fs)) {
        const int saved = errno;
        (void)nbt_fs_unlink(fs, next, "manager", NULL);
        errno = saved;
        return -1;
    }
    return 0;
}

int controller(nbt_fs *fs, const char *key, int on) {
    char text[NBT_CONTROLLER_CONFIG_MAX + 1];
    nbt_ccs_config config;
    (void)nbt_controller_config_load(fs, &config);
    if (!strcmp(key, "invert")) {
        config.invert = on;
    } else {
        config.release = (uint8_t)on;
    }
    const int n = nbt_controller_config_format(&config, text, sizeof(text));
    if (n < 0) {
        errno = EINVAL;
        return -1;
    }
    return replace(fs, NBT_FS_MANAGER_CONTROLLER_CONFIG_NEXT, NBT_FS_MANAGER_CONTROLLER_CONFIG,
                   text, (size_t)n);
}

/* The screen's language (nbt/model/language.hpp): more choices than a declaration allows. */
int language(nbt_fs *fs, const char *value) {
    int choice = model::kLanguageAuto;
    char text[model::kLanguageFileMax + 1];
    if (!model::languageSettingParse(value, choice)) {
        errno = EINVAL;
        return -1;
    }
    const size_t n = strlen(model::languageSettingCode(choice));
    memcpy(text, model::languageSettingCode(choice), n);
    text[n] = '\n';
    return replace(fs, NBT_FS_MANAGER_LANGUAGE_NEXT, NBT_FS_MANAGER_LANGUAGE, text, n + 1);
}

/* "shortcut<n>" to <app> or off (nbt/manager_settings.h). */
int shortcut(nbt_fs *fs, const char *key, const char *value) {
    char apps[NBT_SHORTCUTS][NBT_ID_MAX + 1];
    const unsigned slot = static_cast<unsigned>(key[8] - '1');
    const bool off = !strcmp(value, "off");
    if (strlen(key) != 9 || slot >= NBT_SHORTCUTS ||
        (!off && (!nbt_token_valid(value, NBT_ID_MAX, 0) || !strcmp(value, "manager")))) {
        errno = EINVAL;
        return -1;
    }
    if (nbt_manager_shortcuts_load(fs, apps)) {
        return -1;
    }
    char text[NBT_SHORTCUTS * (NBT_ID_MAX + 1) + 1];
    size_t n = 0;
    for (unsigned i = 0; i < NBT_SHORTCUTS; ++i) {
        const char *app =
            i == slot ? (off ? "" : value) : (!off && !strcmp(apps[i], value) ? "" : apps[i]);
        const size_t length = strlen(app);
        memcpy(text + n, app, length);
        n += length;
        text[n++] = '\n';
    }
    return replace(fs, NBT_FS_MANAGER_SHORTCUTS_NEXT, NBT_FS_MANAGER_SHORTCUTS, text, n);
}
int loadLegacy(nbt_fs *fs, nbt_settings *settings) {
    nbt_ccs_config config;
    if (declare(settings)) {
        return -1;
    }
    const int log = nbt_fs_exists(fs, NBT_FS_MANAGER_LOG, "manager", NULL);
    if (log < 0) {
        return -1;
    }
    (void)nbt_controller_config_load(fs, &config);
    setValue(settings, "debug_log", kOnOff[log != 0]);
    setValue(settings, "invert", kOnOff[config.invert != 0]);
    setValue(settings, "release", kOnOff[config.release != 0]);
    storage::ManagedRoot root(*fs);
    storage::PhoneStore phones(root);
    setValue(settings, "phone_open", kOnOff[phones.openEnabled()]);
    setValue(settings, "connection", storage::connectionModeCode(phones.connectionMode()));
    setValue(settings, "motion", kOnOff[nbt_manager_motion(fs) != 0]);
    setValue(settings, "native_audio", nbt_manager_native_audio(fs) ? "media" : "interrupt");
    setValue(settings, "hud", nbt_manager_hud(fs, 0));
    setValue(settings, "hud_layout", nbt_manager_hud(fs, 1));
    int choice = model::kThemeAuto;
    if (!model::themeSettingLoad(fs, choice)) {
        setValue(settings, "theme", model::themeSettingCode(choice));
    }
    return 0;
}

int setLegacy(nbt_fs *fs, const char *key, const char *value) {
    nbt_settings settings;
    if (!fs || !key || !value) {
        errno = EINVAL;
        return -1;
    }
    if (!strcmp(key, "phone_open") || !strcmp(key, "connection")) {
        return managerPhoneSettingSet(fs, key, value);
    }
    if (!strcmp(key, "language")) {
        return language(fs, value);
    }
    if (!strncmp(key, "shortcut", 8)) {
        return shortcut(fs, key, value);
    }
    if (declare(&settings)) {
        return -1;
    }
    const int index = nbt_settings_find(&settings, key);
    if (index < 0 || !nbt_setting_allows(&settings.items[index], value)) {
        errno = EINVAL;
        return -1;
    }
    static const struct { // one word in a file of its own
        const char *key;
        nbt_fs_path_kind next, kind;
    } kWords[] = {{"native_audio", NBT_FS_MANAGER_NATIVE_AUDIO_NEXT, NBT_FS_MANAGER_NATIVE_AUDIO},
                  {"theme", NBT_FS_MANAGER_THEME_NEXT, NBT_FS_MANAGER_THEME},
                  {"hud", NBT_FS_MANAGER_HUD_NEXT, NBT_FS_MANAGER_HUD},
                  {"hud_layout", NBT_FS_MANAGER_LAYOUT_NEXT, NBT_FS_MANAGER_LAYOUT},
                  {"motion", NBT_FS_MANAGER_MOTION_NEXT, NBT_FS_MANAGER_MOTION}};
    for (size_t i = 0; i < sizeof(kWords) / sizeof(kWords[0]); ++i) {
        if (!strcmp(key, kWords[i].key)) {
            const size_t n = strlen(value);
            char text[16];
            memcpy(text, value, n); // a declared choice: at most "interrupt"
            text[n] = '\n';
            return replace(fs, kWords[i].next, kWords[i].kind, text, n + 1);
        }
    }
    const int on = !strcmp(value, "on");
    if (!strcmp(key, "debug_log")) {
        return debugLog(fs, on);
    }
    return controller(fs, key, on);
}

} // namespace

core::Result<sdk::SettingsList> ManagerSettings::load(const storage::ManagedRoot &root) {
    sdk::SettingsList settings;
    if (!root.valid() || loadLegacy(const_cast<nbt_fs *>(root.legacy()), &settings.legacy())) {
        return core::Result<sdk::SettingsList>::failure(
            core::Status::error(errno ? errno : EIO, "manager settings load failed"));
    }
    return core::Result<sdk::SettingsList>::success(std::move(settings));
}

core::Status ManagerSettings::set(const storage::ManagedRoot &root, const char *key,
                                  const char *value) {
    if (!root.valid() || setLegacy(const_cast<nbt_fs *>(root.legacy()), key, value)) {
        return core::Status::error(errno ? errno : EIO, "manager setting save failed");
    }
    return core::Status();
}

} // namespace lifecycle
} // namespace nbt

extern "C" {

int nbt_manager_settings_load(nbt_fs *fs, nbt_settings *settings) {
    if (!fs || !settings) {
        errno = EINVAL;
        return -1;
    }
    const nbt::storage::ManagedRoot root(*fs);
    nbt::core::Result<nbt::sdk::SettingsList> loaded = nbt::lifecycle::ManagerSettings::load(root);
    if (!loaded.get()) {
        return -1;
    }
    *settings = loaded.value().legacy();
    return 0;
}

int nbt_manager_settings_set(nbt_fs *fs, const char *key, const char *value) {
    if (!fs) {
        errno = EINVAL;
        return -1;
    }
    const nbt::storage::ManagedRoot root(*fs);
    return nbt::lifecycle::ManagerSettings::set(root, key, value).ok() ? 0 : -1;
}

} // extern "C"
