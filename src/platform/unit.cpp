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

} // namespace

const Unit kEvo = {"qnx6.5-armv7le",
                   40,
                   "NBTevo_",
                   "/opt/hmi/ID5/data/ro",
                   "/fs/sda0",
                   "/opt/sys/etc/starter.cfg",
                   true, // QNX Screen
                   kEvoDsi,
                   "wfd0", // Wi-Fi Direct group, brought up over MOST
                   "uap0", // the CarPlay hotspot
                   true,
                   NULL,
                   false, // BMW's DSI classes
                   "MOSTSubSystem",
                   5};
/* HmiMain3D reads BMW's /opt/hmi/data/ro/Plugins (read-only), then this
 * folder's Plugins, writable; the capture shim hooks Evo's DSI library only.
 * Its only Wi-Fi is iDrive's WLAN access point, uap0 (Marvell 88W8688, no
 * Wi-Fi Direct), on when iDrive's WLAN is: read, never switched. */
const Unit kOriginalNbt = {"qnx6.5-x86",
                           3,
                           "NBT_",
                           "/var/opt/hmi/data/rw",
                           NULL,
                           NULL,
                           false, // no QNX Screen
                           kOriginalNbtDsi,
                           "uap0",
                           NULL,
                           false,
                           "/opt/conn/bin/uaputl",
                           true, // BMW's C DSI functions
                           "MOSTSubSystemIntel",
                           4};

namespace {

#if defined(__QNX__) && defined(__X86__)
constexpr const Unit *kBuilt = &kOriginalNbt;
#else
constexpr const Unit *kBuilt = &kEvo;
#endif

#ifndef __QNX__
const Unit *selected = kBuilt;
#endif

} // namespace

const Unit &unit() {
#ifndef __QNX__
    return *selected;
#else
    return *kBuilt;
#endif
}

const Unit *unitOf(const char *platform) {
    if (platform && !strcmp(platform, kEvo.platform)) {
        return &kEvo;
    }
    return platform && !strcmp(platform, kOriginalNbt.platform) ? &kOriginalNbt : NULL;
}

#ifndef __QNX__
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
