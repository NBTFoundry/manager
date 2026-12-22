// SPDX-License-Identifier: MPL-2.0
#include "nbt/process/bridge_environment.hpp"
#include "nbt/capture/protocol.h"
#include "nbt/gui/car_language.hpp"
#include "nbt/gui/hmi_hold.hpp"
#include "nbt/launcher/shim_trial.hpp"
#include "nbt/log.h"
#include "nbt/manager_settings.h"
#include "nbt/model/language.hpp"
#include "nbt/model/theme.hpp"
#include "nbt/process/companion_files.hpp"
#include "nbt/storage/files_root.hpp"
#include "nbt/storage/phone_store.hpp"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace nbt {
namespace process {
bool filesDir(const char *app, char *out, size_t size) {
    storage::FilesRoot root;
    core::Status status = root.open(storage::FilesRoot::location());
    if (status.ok()) {
        status = root.appDir(app, true, core::Span<char>(out, size));
    }
    if (!status.ok()) {
        nbt_logf("host %s: files unavailable: %s (errno %d)", app, status.message(), status.code());
        return false;
    }
    return true;
}
size_t bridgeEnvironment(nbt_app_environment *out, size_t count, const nbt_bridge_version &grant,
                         const char *launch, const nbt_fs *fs, const char *app,
                         const nbt_bridge_requirement *bridge) {
    // Every app receives the manager's effective language at launch, including
    // headless services and health checks. Never pass the unresolved "auto".
    const char *carLanguagePath = gui::kCarLanguagePath;
#ifdef NBT_TESTING
    carLanguagePath = getenv("NBT_TEST_CAR_LANGUAGE");
#endif
    int languageChoice = model::kLanguageAuto;
    (void)model::languageSettingLoad(const_cast<nbt_fs *>(fs), languageChoice);
    unsigned carLanguageValue = 0;
    model::Language carLanguage = model::LangEn;
    if (carLanguagePath && gui::carLanguageRead(carLanguagePath, carLanguageValue)) {
        (void)model::languageFromCar(carLanguageValue, carLanguage);
    }
    snprintf(out->text[count], sizeof(out->text[0]), "NBT_LANGUAGE=%s",
             model::languageCode(model::languageEffective(languageChoice, carLanguage)));
    out->list[count] = out->text[count];
    ++count;
    if (grant.major) {
        snprintf(out->text[count], sizeof(out->text[0]), "NBT_BRIDGE=%u.%u", grant.major,
                 grant.minor);
        out->list[count] = out->text[count];
        ++count;
        snprintf(out->text[count], sizeof(out->text[0]), "NBT_BRIDGE_CAPS=%s", grant.caps);
        out->list[count] = out->text[count];
        ++count;
    }
    // Descriptors exist only for a user launch (the host maps them; docs/app-bridge.md).
    static const char *const channels[][2] = {{"status", "NBT_STATUS_FD=5"},
                                              {"most", "NBT_MOST_FD=6"},
                                              {"gamepad", "NBT_GAMEPAD_FD=7"},
                                              {"controller", "NBT_CONTROLLER_FD=8"},
                                              {"hold", "NBT_HOLD_FD=9"},
                                              {"diag", "NBT_DIAG_FD=10"},
                                              {"companion", "NBT_COMPANION_FD=11"},
                                              {"touch", "NBT_TOUCH_FD=12"},
                                              {"mic", "NBT_MIC_FD=13"},
                                              {"someip", "NBT_SOMEIP_FD=14"},
                                              {"dsi", "NBT_DSI_FD=15"},
                                              {"accessory", "NBT_ACCESSORY_FD=16"},
                                              {"wifi", "NBT_WIFI_FD=17"},
                                              {"spp", "NBT_SPP_FD=18"},
                                              {"tap", "NBT_TAP_FD=19"},
                                              {"capture", "NBT_CAPTURE_FD=20"},
                                              {"hud", "NBT_HUD_FD=21"}};
    const bool user = launch && !strcmp(launch, "user");
    for (unsigned i = 0; user && i < sizeof(channels) / sizeof(channels[0]); ++i) {
        if (nbt_bridge_cap_has(grant.caps, channels[i][0])) {
            strcpy(out->text[count], channels[i][1]);
            out->list[count] = out->text[count];
            ++count;
        }
    }
    if (user && fs && nbt_bridge_cap_has(grant.caps, "wifi")) {
        storage::ManagedRoot root;
        if (root.initialize(fs->root).ok()) {
            const int phones = storage::PhoneStore(root).wifiCount();
            if (phones >= 0) {
                snprintf(out->text[count], sizeof(out->text[0]), "NBT_WIFI_PHONE_COUNT=%d", phones);
                out->list[count] = out->text[count];
                ++count;
            }
        }
    }
    // Capability `service`: which of the application's two processes this is
    // (the service is granted no `show`; docs/service-bridge.md).
    if (user && nbt_bridge_cap_has(grant.caps, "service")) {
        strcpy(out->text[count],
               nbt_bridge_cap_has(grant.caps, "show") ? "NBT_ROLE=app" : "NBT_ROLE=service");
        out->list[count] = out->text[count];
        ++count;
    }
    const char *dir = nbt_fs_bridge_dir(fs);
    char path[200]; // /dev/shmem/nbt-bridge1-<48>.hmi, well within an entry
    if (user && app && dir && nbt_bridge_cap_has(grant.caps, "hold") &&
        !nbt::gui::appHoldAnswerPath(dir, app, path, sizeof(path))) {
        snprintf(out->text[count], sizeof(out->text[0]), "NBT_HOLD_STATE=%s", path);
        out->list[count] = out->text[count];
        ++count;
    }
    if (user && app && dir && nbt_bridge_cap_has(grant.caps, "companion") &&
        !companionEventsPath(dir, app, path, sizeof(path))) {
        snprintf(out->text[count], sizeof(out->text[0]), "NBT_COMPANION_EVENTS=%s", path);
        out->list[count] = out->text[count];
        ++count;
    }
    if (user && dir && nbt_bridge_cap_has(grant.caps, "car-data")) {
        snprintf(out->text[count], sizeof(out->text[0]), "NBT_CDS_DIR=%s", dir);
        out->list[count] = out->text[count];
        ++count;
    }
    if (user && bridge && bridge->net[0] && nbt_bridge_cap_has(grant.caps, "net")) {
        snprintf(out->text[count], sizeof(out->text[0]), "NBT_NET=%s", bridge->net);
        out->list[count] = out->text[count];
        ++count;
    }
    // The manager's native_audio setting: the SDK's audio route, and an
    // application's own player, build this connection instead of their default,
    // and play into the io-amp input its source plays.
    // Without the capture shim in this start of iDrive nothing hides that
    // connection, and iDrive takes the screen from the application a second
    // after its first sound (car, 0.10.0, after a wake-up): the interrupt
    // input then, as with the setting off. An application that holds iDrive
    // itself (`hold`) keeps the screen either way.
    const bool media = user && fs && nbt_manager_native_audio(const_cast<nbt_fs *>(fs));
    const bool bare =
        media && !nbt_bridge_cap_has(grant.caps, "hold") && launcher::carRunsWithoutShim();
    if (bare) {
        nbt_logf("host %s: native audio: no capture shim in this start of iDrive, which would "
                 "take the screen for the media source; the interrupt input instead",
                 app ? app : "?");
    }
    if (media && !bare) {
        snprintf(out->text[count], sizeof(out->text[0]), "NBT_AUDIO_CONN=0x%x",
                 NBT_NATIVE_AUDIO_MEDIA_CONN);
        out->list[count] = out->text[count];
        ++count;
        strcpy(out->text[count], "NBT_AUDIO_A2I=" NBT_NATIVE_AUDIO_MEDIA_INPUT);
        out->list[count] = out->text[count];
        ++count;
        // iDrive would switch to that source's own screen: whoever builds the
        // connection notes it here first, and the capture shim keeps it from
        // iDrive's connection table (docs/input-capture.md).
        strcpy(out->text[count], "NBT_AUDIO_ROUTE_NOTE=" NBT_CAPTURE_ROUTE_PATH);
        out->list[count] = out->text[count];
        ++count;
        // The table as it is, for its route to build again, when it lets its
        // connection go, the one it took the place of (the driver's music).
        strcpy(out->text[count], "NBT_AUDIO_TABLE=" NBT_CAPTURE_TABLE_PATH);
        out->list[count] = out->text[count];
        ++count;
    }
    // The look of the manager's own screen (its Theme setting, else the car's
    // make): an application on the panel may match it.
    if (user && fs && nbt_bridge_cap_has(grant.caps, "show")) {
        const char *make = model::kCarMakePath;
#ifdef NBT_TESTING
        make = getenv("NBT_TEST_CAR_MAKE");
#endif
        int choice = model::kThemeAuto;
        (void)model::themeSettingLoad(const_cast<nbt_fs *>(fs), choice);
        snprintf(out->text[count], sizeof(out->text[0]), "NBT_THEME=%s",
                 model::themeCode(model::themeEffective(choice, model::themeCarRead(make))));
        out->list[count] = out->text[count];
        ++count;
        // Animations switched off: its screens stay still too.
        if (!nbt_manager_motion(const_cast<nbt_fs *>(fs))) {
            strcpy(out->text[count], "NBT_MOTION=off");
            out->list[count] = out->text[count];
            ++count;
        }
    }
    return count;
}
} // namespace process
} // namespace nbt
