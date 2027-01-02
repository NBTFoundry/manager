// SPDX-License-Identifier: MPL-2.0
#include "nbt/platform/unit.hpp"

#include <stddef.h>
#include <stdlib.h>
#include <string.h>

namespace nbt {
namespace platform {

namespace {

const char *const kEvoDsi[] = {"/opt/sys/lib/libsys_dsi_colibry.gpp.so.8",
                               "/fs/sda0/opt/sys/lib/libsys_dsi_colibry.gpp.so.8", NULL};
/* The original NBT's: the C functions under its DSI classes (docs/controller-input.md). */
const char *const kOriginalNbtDsi[] = {"/opt/sys/lib/libsys_dsi_base.so.2", NULL};
const char *const kVmostClient[] = {"/usr/local/lib/libvmostclient.so.1", NULL};

} // namespace

const Unit kEvo = {"qnx6.5-armv7le",
                   40,
                   0,
                   NULL,
                   "QNX",
                   "6.5",
                   "/opt/sys/etc/nbt_version.txt",
                   "NBTevo_",
                   "/opt/hmi/ID5/data/ro",
                   "/fs/sda0",
                   "/opt/sys/etc/starter.cfg",
                   kQnxScreen,
                   "/mnt/share/nbt-manager",
                   kEvoDsi,
                   "wfd0", // Wi-Fi Direct group, brought up over MOST
                   "uap0", // the CarPlay hotspot
                   true,
                   NULL,
                   NULL,
                   true,
                   kDsiClasses,
                   "MOSTSubSystem",
                   5,
                   "/var/opt",
                   true,
                   "/opt/sys/bin/LayerManagerControl",
                   true,
                   false,
                   false};
/* HmiMain3D reads BMW's /opt/hmi/data/ro/Plugins (read-only), then this
 * folder's Plugins, writable; the capture shim hooks Evo's DSI library only.
 * Its only Wi-Fi is iDrive's WLAN access point, uap0 (Marvell 88W8688, no
 * Wi-Fi Direct), on when iDrive's WLAN is: read, never switched. */
const Unit kOriginalNbt = {"qnx6.5-x86",
                           3,
                           0,
                           NULL,
                           "QNX",
                           "6.5",
                           "/opt/sys/etc/nbt_version.txt",
                           "NBT_",
                           "/var/opt/hmi/data/rw",
                           NULL,
                           NULL,
                           kWal,
                           "/mnt/share/nbt-manager",
                           kOriginalNbtDsi,
                           "uap0",
                           NULL,
                           false,
                           "/opt/conn/bin/uaputl",
                           NULL,
                           true,
                           kDsiFunctions,
                           "MOSTSubSystemIntel",
                           4,
                           "/var/opt",
                           true,
                           NULL,
                           false,
                           true,
                           true};
/* Linux (docs/entrynav2.md). Its system partition, "/", is read-only and holds
 * the plugin alone; the manager is on the data partition, mounted at the other
 * units' path. The applications' files stay outside that mount, where nothing
 * can run. Its Wi-Fi is iDrive's access point. */
const Unit kEntryNav2 = {"linux3.12-armv7hf",
                         40,
                         0x400, // EF_ARM_ABI_FLOAT_HARD
                         "qnx6.5-armv7le",
                         "Linux",
                         "3.12",
                         "/etc/version",
                         "",
                         "/opt/hmi/data/ro",
                         "/",
                         NULL, // no capture shim
                         kWayland,
                         "/var/local/data/nbt-files",
                         kVmostClient,
                         "wlan0",
                         NULL,
                         false,
                         NULL,
                         "/tmp/wland/ap.conf",
                         false,
                         kVmost,
                         "MOSTSubSystem",
                         5,
                         "/var/local/data",
                         false,
                         "/usr/bin/LayerManagerControl",
                         true,
                         false,
                         false};

namespace {

#if defined(NBT_ENTRYNAV2)
constexpr const Unit *kBuilt = &kEntryNav2;
#elif defined(__QNX__) && defined(__X86__)
constexpr const Unit *kBuilt = &kOriginalNbt;
#else
constexpr const Unit *kBuilt = &kEvo;
#endif

#if !defined(__QNX__) && !defined(NBT_ENTRYNAV2)
#define NBT_SELECT_UNIT 1
const Unit *selected = kBuilt;
#endif

} // namespace

const Unit &unit() {
#ifdef NBT_SELECT_UNIT
    return *selected;
#else
    return *kBuilt;
#endif
}

const Unit *unitOf(const char *platform) {
    const Unit *const units[] = {&kEvo, &kOriginalNbt, &kEntryNav2};
    for (size_t i = 0; platform && i < sizeof(units) / sizeof(units[0]); ++i) {
        if (!strcmp(platform, units[i]->platform)) {
            return units[i];
        }
    }
    return NULL;
}

#ifdef NBT_SELECT_UNIT
void selectUnit(const Unit &unit) {
    selected = &unit;
}

bool selectUnitOption(int &argc, char **&argv) {
    if (argc < 2 || strcmp(argv[1], "--platform")) {
        return true;
    }
    const Unit *chosen = argc > 2 ? unitOf(argv[2]) : NULL;
    if (!chosen) {
        return false;
    }
    selectUnit(*chosen);
    argv[2] = argv[0];
    argc -= 2;
    argv += 2;
    return true;
}
#endif

#ifdef NBT_TESTING
bool selectUnitFromEnvironment() {
    const char *platform = getenv("NBT_TEST_PLATFORM");
    const Unit *chosen = platform ? unitOf(platform) : &unit();
    if (chosen) {
        selectUnit(*chosen);
    }
    return chosen != NULL;
}
#endif

} // namespace platform
} // namespace nbt
