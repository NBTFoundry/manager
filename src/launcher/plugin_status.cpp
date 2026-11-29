// SPDX-License-Identifier: MPL-2.0
#include "nbt/launcher/plugin_status.hpp"

#include "nbt/fs.h"
#include "nbt/launcher/hmi_restart.hpp"
#include "nbt/util.h"

#include <stddef.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

namespace nbt {
namespace launcher {

/* iDrive's own plugin, installed as <hmiRoot>/Plugins/NbtManager/libNbtManager.so
 * (storage/hmi_plugin_dir.cpp). Its basename is what HmiMain3D maps. */
static const char kPluginLibrary[] = "libNbtManager.so";
static const char kPluginPath[] = "Plugins/NbtManager/libNbtManager.so";

/* The plugin maps during HmiMain3D's remote-HMI start; this leaves margin for
 * a probe that arrives just after a start. The installer only probes on a
 * user's Connect, well after iDrive is up. */
static const uint64_t kMapGraceNs = 15ull * 1000000000ull;

const char *pluginStatusToken(PluginStatus status) {
    switch (status) {
    case PluginStatus::NotInstalled:
        return "not-installed";
    case PluginStatus::NoIdrive:
        return "no-idrive";
    case PluginStatus::Loaded:
        return "loaded";
    case PluginStatus::PendingRestart:
        return "pending-restart";
    case PluginStatus::NotCoded:
        return "not-coded";
    }
    return "unknown";
}

PluginStatus decidePluginStatus(bool pluginInstalled, bool hmiRunning, bool pluginLoaded,
                                bool hmiRestartedSinceInstall, bool hmiUpLongEnough) {
    if (!pluginInstalled) {
        return PluginStatus::NotInstalled;
    }
    if (!hmiRunning) {
        return PluginStatus::NoIdrive;
    }
    if (pluginLoaded) {
        return PluginStatus::Loaded;
    }
    if (hmiRestartedSinceInstall && hmiUpLongEnough) {
        return PluginStatus::NotCoded;
    }
    return PluginStatus::PendingRestart;
}

namespace {

/* The installed plugin library's mtime in ns, or 0 when it is absent. */
uint64_t pluginInstalledNs(const char *hmiRoot) {
    char path[NBT_PATH_MAX];
    if (!hmiRoot ||
        snprintf(path, sizeof(path), "%s/%s", hmiRoot, kPluginPath) >= (int)sizeof(path)) {
        return 0;
    }
    struct stat st;
    if (stat(path, &st) != 0) {
        return 0;
    }
    return (uint64_t)st.st_mtime * 1000000000ull;
}

uint64_t realtimeNs() {
    struct timespec now;
    if (clock_gettime(CLOCK_REALTIME, &now) != 0) {
        return 0;
    }
    return (uint64_t)now.tv_sec * 1000000000ull + (uint64_t)now.tv_nsec;
}

} // namespace

PluginStatus carPluginStatus(const char *hmiRoot) {
    const uint64_t installed = pluginInstalledNs(hmiRoot);
    const pid_t hmi = carRestartOps().findHmi(NULL);
    const bool loaded = hmi > 0 && processHasLibrary(hmi, kPluginLibrary);
    const uint64_t hmiStart = hmi > 0 ? processStartNs(hmi) : 0;
    const uint64_t now = realtimeNs();
    /* Unknown times stay on the safe side: without a usable comparison the
     * caller is told to restart, never that the car is uncoded. */
    const bool restarted = installed != 0 && hmiStart != 0 && hmiStart > installed;
    const bool upLongEnough = hmiStart != 0 && now > hmiStart && now - hmiStart >= kMapGraceNs;
    return decidePluginStatus(installed != 0, hmi > 0, loaded, restarted, upLongEnough);
}

int pluginStatusReport(const char *hmiRoot, FILE *out) {
    fprintf(out, "PLUGIN %s\n", pluginStatusToken(carPluginStatus(hmiRoot)));
    return 0;
}

} // namespace launcher
} // namespace nbt
