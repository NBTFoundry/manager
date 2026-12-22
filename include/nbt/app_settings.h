// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_APP_SETTINGS_H
#define NBT_APP_SETTINGS_H

/* Stored application settings (see nbt/settings.h). The declaration of the
 * installed package is state/<app>/settings.schema, written when the
 * application is provisioned and when an installation is confirmed, so a
 * failed update keeps the previous one. The user's values are
 * state/<app>/settings. Both are replaced atomically through a .next file.
 * A bounded in-place data/<app>/settings snapshot is published afterwards. */

#include "nbt/bridge.h"
#include "nbt/fs.h"
#include "nbt/settings.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The declaration with the user's values applied. An application without a
 * stored declaration has no settings (count 0). Unreadable values leave the
 * defaults. Returns -1 when the declaration cannot be read. */
int nbt_app_settings_load(nbt_fs *fs, const char *app, nbt_settings *settings);
int nbt_app_settings_save_schema(nbt_fs *fs, const char *app, const nbt_settings *schema);
/* Sets one declared choice under the app transaction lock. Callers must not
 * already hold that lock: POSIX locks belong to a process, not a descriptor.
 * A late snapshot failure may leave the durable choice saved; retry repairs it. */
int nbt_app_settings_set(nbt_fs *fs, const char *app, const char *key, const char *value);

/* The environment an application starts with: NBT_LAUNCH=<launch> ("user"
 * when started from the menu, "check" for the health check of an update),
 * NBT_BRIDGE and NBT_BRIDGE_CAPS only for bridge applications, then
 * NBT_SETTING_<KEY>=<value> for each setting, after the HMI's PATH and
 * runtime variables (nbt/process/hmi_environment.hpp). Hosts granted status also pass
 * NBT_STATUS_FD=5 for user launches; health checks have no status descriptor.
 * User launches granted most get NBT_MOST_FD=6 and gamepad grants get
 * NBT_GAMEPAD_FD=7; the
 * host adds NBT_SURFACE for `show` (nbt_app_surface_claim) and NBT_PANEL for `panel`. Settings that
 * cannot be read are left out; the application then uses its own defaults. Every app gets
 * NBT_LANGUAGE (the resolved screen language at launch), NBT_DATA_DIR, and NBT_ASSETS_DIR when its
 * package carries asset files (apps/<app>/assets, PROTOCOL.md "Assets"); live-settings grants get
 * NBT_SETTINGS_FILE, refreshed before launch; files grants get NBT_FILES_DIR when the files root
 * opens (storage/files_root.hpp), else nothing. An unsafe data directory or live snapshot refuses
 * launch. `available` lists the capabilities available now (NULL: all implemented), as for
 * nbt_bridge_check. */
#define NBT_APP_ENV_TEXT_MAX (16 + NBT_BRIDGE_CAPS_MAX + 1)
/* text is indexed like list, whose first entries may point elsewhere: the
 * HMI's runtime variables (at most 5), data dir, assets dir, settings file, files dir, then
 * bridge (2), status, MOST, gamepad, controller, touch, mic, SOME/IP, DSI, accessory, Wi-Fi,
 * SPP, tap, capture, HUD, hold (2), diag, companion (2), role, car data, network, audio connection,
 * input, note and table, theme, language, launch and the settings: at most NBT_SETTINGS_MAX + 41
 * entries. A host adds NBT_AUDIO_MIXER in `mixer` NBT_SURFACE in `surface` and NBT_PANEL in
 * `panel`, then the NULL. */
typedef struct {
    char text[NBT_SETTINGS_MAX + 41][NBT_APP_ENV_TEXT_MAX];
    char *list[NBT_SETTINGS_MAX + 45];
    char data_dir[NBT_PATH_MAX + 16];
    char assets_dir[NBT_PATH_MAX + 16];
    char settings_file[NBT_PATH_MAX + 20];
    char files_dir[NBT_PATH_MAX + 16];
    char surface[24];
    char panel[32];
    char mixer[48];         /* NBT_AUDIO_MIXER, added by a host (docs/audio-mixer.md) */
    char library_path[512]; /* the HMI's LD_LIBRARY_PATH with /opt/mm/lib */
    char preload[512];      /* LD_PRELOAD with capture shim stripped */
} nbt_app_environment;

int nbt_app_environment_build(nbt_fs *fs, const char *app, const char *launch,
                              const nbt_bridge_requirement *bridge, const char *available,
                              nbt_app_environment *out);

#ifdef __cplusplus
}
#endif
#endif
