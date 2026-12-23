// SPDX-License-Identifier: MPL-2.0
#include "nbt/target.h"
#include "nbt/platform/unit.hpp"

#include <string.h>

int nbt_target_compatible(const char *system, const char *release, int cpu) {
    const nbt::platform::Unit &unit = nbt::platform::unit();
    const size_t length = strlen(unit.systemRelease);
    return system && release && cpu == 1 && !strcmp(system, unit.system) &&
           !strncmp(release, unit.systemRelease, length) &&
           (!release[length] || release[length] == '.');
}
