// SPDX-License-Identifier: MPL-2.0
#include "nbt/process/display.hpp"
#include "nbt/gui/car_data_relay.hpp"
#include "nbt/gui/hmi_hold.hpp"
#include "nbt/manager_settings.h"
#include "nbt/process/child_spawn.hpp"
#include "nbt/process/hud.hpp"
#include "nbt/process/sandbox_limits.hpp"
#include "nbt/util.h"
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <sys/wait.h>
#include <unistd.h>
extern char **environ;
namespace nbt {
namespace process {
namespace {
volatile sig_atomic_t exiting = 0;
void finish(int) {
    exiting = 1;
}
const char route[] = "navigation.guidanceStatus";
} // namespace
bool guidanceIdle(const char *dir) {
    char path[256], buf[NBT_CDS_LINE_MAX + 1], text[NBT_CDS_VALUE_MAX + 1];
    if (gui::carDataValuePath(dir, route, path, sizeof(path))) {
        return false;
    }
    int n = gui::shmemReadLine(path, buf, sizeof(buf));
    uint64_t seq = 0;
    if (n <= 0 || nbt_cds_value_parse(buf, size_t(n), &seq, text)) {
        return false;
    }
    // JSON whitespace outside the one allowed key and value.
    char *end = text;
    bool quoted = false;
    for (char *p = text; *p; p++) {
        if (*p == '"') {
            quoted = !quoted;
        }
        if (quoted || *p != ' ') {
            *end++ = *p;
        }
    }
    *end = 0;
    return !strcmp(text, "0") || !strcmp(text, "{\"guidanceStatus\":0}");
}
namespace {
bool setting(const char *dir, char (&name)[24]) {
    nbt_fs fs;
#ifdef NBT_TESTING
    const char *root = dir;
#else
    (void)dir;
    const char *root = "/var/opt/nbt-manager";
#endif
    if (nbt_fs_init(&fs, root, NULL, 0)) {
        return false;
    }
    const char *profile = nbt_manager_hud(&fs, 0);
    if (!strcmp(profile, "off")) {
        return false;
    }
    const char *layout = !strcmp(profile, "6wa") ? nbt_manager_hud(&fs, 1) : "f20";
    snprintf(name, sizeof(name), "%s%s%s", profile, strcmp(layout, "f20") ? "-" : "",
             strcmp(layout, "f20") ? layout : "");
    return true;
}
} // namespace
void displayText(const nbt_hud_frame &f, char (&line)[100]) {
    if (f.kind != NBT_HUD_DRIVE) {
        snprintf(line, sizeof(line), "%s", f.kind == NBT_HUD_DRAW ? "" : f.label);
        return;
    }
    char gear[10] = {};
    if (f.detail > 3) {
        snprintf(gear, sizeof(gear), "D%u", unsigned(f.detail - 3));
    } else if (f.detail) {
        gear[0] = " PRN"[f.detail];
    }
    if (nbt_hud_number(f) == UINT32_MAX) {
        snprintf(line, sizeof(line), "%s", gear);
    } else {
        snprintf(line, sizeof(line), "%u RPM%s%s", unsigned(nbt_hud_number(f)), gear[0] ? " " : "",
                 gear);
    }
}
void Hud::shutdown() {
    if (pid_ <= 0) {
        return;
    }
    kill(pid_, SIGTERM);
    for (unsigned i = 0; i < 30; i++) {
        pid_t result = waitpid(pid_, NULL, WNOHANG);
        if (result == pid_ || (result < 0 && errno == ECHILD)) {
            pid_ = -1;
            return;
        }
        usleep(10000);
    }
    kill(pid_, SIGKILL);
    while (waitpid(pid_, NULL, 0) < 0 && errno == EINTR) {
    }
    pid_ = -1;
}
void Hud::supervise(uint64_t now) {
    if (pid_ > 0) {
        pid_t status = waitpid(pid_, NULL, WNOHANG);
        if (!status || (status < 0 && errno == EINTR)) {
            nbt_hud_frame beat;
            char buf[sizeof(beat) + 1];
            if (gui::shmemReadLine(features_, buf, sizeof(buf)) == int(sizeof(beat))) {
                memcpy(&beat, buf, sizeof(beat));
                if (beat.kind == NBT_HUD_FEATURES && nbt_hud_valid(beat, now)) {
                    retry_ = now + 5000;
                }
            }
            if (now > retry_) {
                shutdown();
            }
            return;
        }
        pid_ = -1;
        retry_ = now + 3000;
    }
    if (now < retry_ || !appExecWrapper()) {
        return;
    }
    retry_ = now + 3000;
    char profile[24];
    if (!setting(dir_, profile) || (!claim_ && !lock_.valid() && !claim())) {
        if (!claim_) {
            lock_.reset();
        }
        return;
    }
    char *args[] = {const_cast<char *>(appExecWrapper()), const_cast<char *>("--display"),
                    const_cast<char *>(dir_), NULL};
    const int fds[] = {0, 1, 2};
    if (spawnChild(args[0], args, environ, fds, 3, &pid_)) {
        pid_ = -1;
    }
    retry_ = now + 5000;
}
int Hud::run(const char *dir) {
    const pid_t parent = getppid();
    char profile[24], features[256], want[256];
    if (parent <= 1 || !setting(dir, profile) ||
        gui::appRecordPath(dir, "display", "features", features, sizeof(features)) ||
        gui::carDataWantPath(dir, "display", want, sizeof(want))) {
        return 2;
    }
    signal(SIGTERM, finish);
    signal(SIGPIPE, SIG_IGN);
    std::unique_ptr<Display> driver = profile[0] == '6' ? mostDisplay(profile) : ipDisplay(dir);
    if (!driver) {
        return 1;
    }
    uint64_t start = 0, next = 0, refresh = 0;
    if (nbt_monotonic_ms(&start)) {
        return 1;
    }
    nbt_hud_packet packet = nbt_hud_packet();
    packet.frame = nbt_hud_make(NBT_HUD_YIELD, start);
    Queue queue = Queue();
    int status = 0;
    for (;;) {
        uint64_t now = 0;
        if (nbt_monotonic_ms(&now)) {
            break;
        }
        if (now >= refresh) {
            char current[24];
            if (!setting(dir, current) || strcmp(current, profile) ||
                gui::carDataWantWrite(dir, "display", now, route)) {
                exiting = 1;
            }
            refresh = now + 800;
        }
        if (getppid() != parent) {
            exiting = 1;
        }
        if (now >= next || exiting) {
            const unsigned mask = driver->capabilities();
            selectFrame(dir, now, packet, mask, queue);
            if (now - start < 2000 || !guidanceIdle(dir)) {
                packet.frame = nbt_hud_make(NBT_HUD_YIELD, now);
            }
            const bool yield = packet.frame.kind == NBT_HUD_YIELD;
            if (exiting && !yield) {
                packet.frame = nbt_hud_make(NBT_HUD_CLEAR, now);
            }
            const nbt_hud_frame f =
                nbt_hud_make(NBT_HUD_FEATURES, now, 0, uint8_t(yield ? 0 : mask));
            if (gui::shmemWriteLine(features, reinterpret_cast<const char *>(&f), sizeof(f))) {
                break;
            }
            next = now + 100;
        }
        if (!driver->tick(packet, now)) {
            status = 1;
            break;
        }
        if (exiting) {
            break;
        }
        usleep(12000);
    }
    unlink(features);
    unlink(want);
    return status;
}
} // namespace process
} // namespace nbt
