// SPDX-License-Identifier: MPL-2.0
#include "nbt/platform/unit.hpp"

#include <stddef.h>
#include <string.h>

namespace nbt {
namespace platform {

const Unit kEvo = {"qnx6.5-armv7le",       40,         "NBTevo_",
                   "/opt/hmi/ID5/data/ro", "/fs/sda0", "/opt/sys/etc/starter.cfg"};
/* HmiMain3D reads BMW's /opt/hmi/data/ro/Plugins (read-only), then this
 * folder's Plugins, writable; the capture shim hooks Evo's DSI library only. */
const Unit kOriginalNbt = {"qnx6.5-x86", 3, "NBT_", "/var/opt/hmi/data/rw", NULL, NULL};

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

} // namespace platform
} // namespace nbt
