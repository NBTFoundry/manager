// SPDX-License-Identifier: MPL-2.0
#include "phone_display.hpp"
#include "nbt/display/surfaces.hpp"
#include "nbt/gui/phone_wake.hpp"
#include "nbt/platform/build.hpp"
#include "nbt/platform/unit.hpp"
#include "nbt/process/hmi_environment.hpp"
#include "plugin_spawn.hpp"
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
namespace nbt {
namespace plugin {
void PhoneDisplayProbe::reset() {
    if (fd >= 0) {
        close(fd);
    }
    fd = -1;
    used = 0;
    if (pid > 0) {
        int status = 0;
        const pid_t reaped = waitpid(pid, &status, WNOHANG);
        if (!reaped) {
            // Keep ownership until reaped: its PID cannot be recycled under us.
            (void)kill(pid, SIGKILL);
        } else if (reaped == pid || (reaped < 0 && errno == ECHILD)) {
            pid = 0;
        }
    }
}
void PhoneDisplayProbe::stop() {
    reset();
    // Finalization only. Polling and starting another probe never block.
    if (pid > 0) {
        int status = 0;
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
        }
        pid = 0;
    }
}
bool PhoneDisplayProbe::start(uint64_t now) {
    reset();
    if (pid > 0) {
        return false;
    }
    otherCount = 0;
    otherNext = -1; // the layer first
    blocking = 0;
    if (!platform::unit().layerControl) {
        why = "the launcher did not start";
        return spawnControl(now, "--screen-check", NULL);
    }
    why = "no LayerManagerControl";
    return spawnControl(now, "layer", "0x80000000");
}
bool PhoneDisplayProbe::spawnControl(uint64_t now, const char *what, const char *id) {
    int ends[2];
    if (pipe(ends)) {
        return false;
    }
    const int nullfd = open("/dev/null", O_RDWR);
    if (nullfd < 0 || fcntl(ends[0], F_SETFD, FD_CLOEXEC) || fcntl(ends[1], F_SETFD, FD_CLOEXEC) ||
        fcntl(ends[0], F_SETFL, O_NONBLOCK)) {
        close(ends[0]);
        close(ends[1]);
        if (nullfd >= 0) {
            close(nullfd);
        }
        return false;
    }
    const char *const tool = platform::unit().layerControl;
    const char *const path = tool ? tool : "/var/opt/nbt-manager/manager/nbt-manager-launcher";
    const char *const words[] = {path, tool ? "get" : what, tool ? what : NULL, id, NULL};
    char *argv[5];
    memcpy(argv, words, sizeof(argv));
    char *env[process::kHmiEnvironmentMax];
    if (!process::hmiEnvironment(env, NULL, 0, false)) {
        close(nullfd);
        close(ends[0]);
        close(ends[1]);
        return false;
    }
    const int map[] = {nullfd, ends[1], nullfd};
    const pid_t child = pluginSpawn(path, map, argv, env, false);
    close(nullfd);
    close(ends[1]);
    if (child < 0) {
        close(ends[0]);
        return false;
    }
    fd = ends[0];
    pid = static_cast<int>(child);
    started = now;
    used = 0;
    output[0] = 0;
    return true;
}
int PhoneDisplayProbe::poll(uint64_t now) {
#if NBT_WAL_CODE // else no build for the unit without LayerManager
    if (!platform::unit().layerControl) {
        return pollWindows(now);
    }
#endif
    return pollLayer(now);
}
#if NBT_WAL_CODE
int PhoneDisplayProbe::pollWindows(uint64_t now) {
    if (fd < 0 || now < started || now - started > kAnswerMs) {
        why = fd < 0 ? "the launcher did not start" : "the launcher did not answer in time";
        reset();
        return 1;
    }
    const int drained = gui::phoneDrain(fd, output, sizeof(output), used);
    if (!drained) {
        return -1;
    }
    unsigned window = 0;
    const int free = drained > 0 ? gui::phoneScreenCheck(output, &window) : -1;
    reset();
    if (free < 0) {
        const char unknown[] = "SCREEN unknown ";
        const size_t length = sizeof(unknown) - 1;
        why = "the launcher's answer unreadable";
        if (drained > 0 && !strncmp(output, unknown, length) && output[length]) {
            output[strcspn(output, "\n")] = 0;
            why = output + length;
        }
        return 1;
    }
    blocking = static_cast<int>(window);
    why = free || window ? NULL : "no place in front of iDrive behind the videos";
    return free;
}
#endif
/* The render order read: 256 must be in it; any other surface is asked for
 * its visibility, one after the other. */
int PhoneDisplayProbe::layerDone(uint64_t now) {
    otherCount = gui::phoneRenderOthers(output, others, kOthersMax);
    reset();
    if (otherCount < 0) {
        why = otherCount == -2 ? "iDrive's surface not on the panel"
                               : "no render order from LayerManager";
        otherCount = 0;
        return 0;
    }
    otherNext = 0;
    if (!otherCount) {
        return 1;
    }
    if (!platform::unit().surfaceAskable) {
        // The manager's own may stay: its show() takes them away. Another program's is in the way.
        for (int i = 0; i < otherCount; ++i) {
            if (!display::managersSurface(others[i])) {
                blocking = others[i];
                return 0;
            }
        }
        return 1;
    }
    char id[16];
    snprintf(id, sizeof(id), "%d", others[0]);
    return spawnControl(now, "surface", id) ? -1 : 0;
}
int PhoneDisplayProbe::pollLayer(uint64_t now) {
    if (fd < 0 || now < started || now - started > kAnswerMs) {
        why = fd < 0 ? "no LayerManagerControl" : "LayerManager did not answer in time";
        reset();
        return 0;
    }
    const int drained = gui::phoneDrain(fd, output, sizeof(output), used);
    if (drained <= 0) {
        if (drained < 0) {
            why = "LayerManager's answer unreadable";
            reset();
        }
        return drained < 0 ? 0 : -1;
    }
    if (otherNext < 0) {
        return layerDone(now);
    }
    // `get surface <id>`: "- visibility: 0" lets iDrive stay alone; anything
    // else (shown, or no answer) keeps the panel busy.
    const bool hidden = gui::phoneSurfaceHidden(output);
    reset();
    if (!hidden) {
        blocking = others[otherNext];
        return 0;
    }
    if (++otherNext == otherCount) {
        return 1;
    }
    char id[16];
    snprintf(id, sizeof(id), "%d", others[otherNext]);
    return spawnControl(now, "surface", id) ? -1 : 0;
}
} // namespace plugin
} // namespace nbt
