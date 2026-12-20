// SPDX-License-Identifier: MPL-2.0
#include "nbt/target.h"
#include <string.h>

int nbt_target_compatible(const char *system, const char *release, int cpu) {
    return system && release && cpu == 1 && !strcmp(system, "QNX") && !strncmp(release, "6.5", 3) &&
           (!release[3] || release[3] == '.');
}
