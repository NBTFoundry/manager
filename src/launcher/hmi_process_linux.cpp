// SPDX-License-Identifier: MPL-2.0
/* nbt/launcher/hmi_restart.hpp's questions about a process on EntryNav2, from
 * /proc (docs/entrynav2.md). */
#ifdef NBT_ENTRYNAV2

#include "nbt/launcher/hmi_restart.hpp"

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

namespace nbt {
namespace launcher {

namespace {

const char *baseName(const char *path) {
    const char *slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}

FILE *processFile(pid_t pid, const char *name) {
    char path[48];
    snprintf(path, sizeof(path), "/proc/%d/%s", static_cast<int>(pid), name);
    return fopen(path, "re");
}

} // namespace

bool processIsHmi(pid_t pid) {
    char path[48], target[256];
    snprintf(path, sizeof(path), "/proc/%d/exe", static_cast<int>(pid));
    const ssize_t n = readlink(path, target, sizeof(target) - 1);
    if (n <= 0) {
        return false;
    }
    target[n] = 0;
    return !strcmp(baseName(target), "HmiMain3D");
}

bool processHasLibrary(pid_t pid, const char *fileName) {
    FILE *maps = processFile(pid, "maps");
    char line[512];
    bool found = false;
    while (maps && !found && fgets(line, sizeof(line), maps)) {
        line[strcspn(line, "\n")] = 0;
        const char *path = strchr(line, '/');
        found = path && !strcmp(baseName(path), fileName);
    }
    if (maps) {
        fclose(maps);
    }
    return found;
}

uint64_t processStartNs(pid_t pid) {
    char line[1024];
    unsigned long long started = 0, booted = 0; // clock ticks since boot; seconds since the epoch
    FILE *stat = processFile(pid, "stat");
    if (stat && fgets(line, sizeof(line), stat)) {
        // Field 22; the second, the program's name in brackets, may hold spaces.
        const char *at = strrchr(line, ')');
        for (int field = 2; at && field < 22; ++field) {
            at = strchr(at + 1, ' ');
        }
        started = at ? strtoull(at + 1, NULL, 10) : 0;
    }
    if (stat) {
        fclose(stat);
    }
    FILE *system = fopen("/proc/stat", "re");
    while (system && !booted && fgets(line, sizeof(line), system)) {
        booted = strncmp(line, "btime ", 6) ? 0 : strtoull(line + 6, NULL, 10);
    }
    if (system) {
        fclose(system);
    }
    const long ticks = sysconf(_SC_CLK_TCK);
    return started && booted && ticks > 0
               ? booted * 1000000000ull +
                     started * (1000000000ull / static_cast<unsigned long long>(ticks))
               : 0;
}

} // namespace launcher
} // namespace nbt

#endif
