// SPDX-License-Identifier: MPL-2.0
#include "nbt/process/display.hpp"
#include "nbt/gui/car_data_relay.hpp"
#include "nbt/gui/hmi_hold.hpp"
#include "nbt/kombi/gate.hpp"
#include "nbt/kombi/navigation.hpp"
#include "nbt/log.h"
#include "nbt/manager_settings.h"
#include "nbt/process/child_spawn.hpp"
#include "nbt/process/display_pip.hpp"
#include "nbt/process/hud.hpp"
#include "nbt/process/sandbox_limits.hpp"
#ifdef NBT_KOMBI_PIP
#include "nbt/kombi/pip.hpp"
#include "nbt/kombi/screen.hpp"
#endif
#include "nbt/util.h"
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <sys/wait.h>
#include <unistd.h>
#include <utility>
extern char **environ;
namespace nbt {
namespace process {
namespace {
volatile sig_atomic_t exiting = 0;
void finish(int) {
    exiting = 1;
}
const char route[] = "navigation.guidanceStatus";
int routeStatus(const char *dir) {
    char path[256], buf[NBT_CDS_LINE_MAX + 1], text[NBT_CDS_VALUE_MAX + 1];
    if (gui::carDataValuePath(dir, route, path, sizeof(path))) {
        return -1;
    }
    const int n = gui::shmemReadLine(path, buf, sizeof(buf));
    uint64_t seq = 0;
    return n > 0 && !nbt_cds_value_parse(buf, size_t(n), &seq, text) ? kombi::navigationStatus(text)
                                                                     : -1;
}
} // namespace
bool guidanceIdle(const char *dir) {
    return routeStatus(dir) == 0;
}
namespace {
bool storage(const char *dir, nbt_fs *fs) {
#ifdef NBT_TESTING
    const char *root = dir;
#else
    (void)dir;
    const char *root = "/var/opt/nbt-manager";
#endif
    return !nbt_fs_init(fs, root, NULL, 0);
}
bool setting(const char *dir, char (&name)[24]) {
    nbt_fs fs;
    if (!storage(dir, &fs)) {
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
// Whether the car, the driver and an application are ready, in the debug log as it changes.
class Trace {
    unsigned last_, lines_;

public:
    Trace() : last_(~0u), lines_(0) {
    }
    void state(bool idle, unsigned mask, unsigned kind) {
        static const char *const kKinds[] = {"nothing", "text",     "RPM and gear", "a turn",
                                             "a hold",  "features", "a map",        "a drawing"};
        const unsigned now = unsigned(idle) << 16 | mask << 8 | kind;
        if (now == last_ || lines_ >= 60) {
            return;
        }
        last_ = now;
        lines_++;
        nbt_logf("display: guidance %s, features %u, applications send %s",
                 idle ? "idle" : "active or unknown", mask,
                 kind == NBT_HUD_VIDEO ? "video" : kKinds[kind & 7]);
    }
};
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
#ifdef NBT_KOMBI_PIP
    // Allow bounded discovery, setup and teardown to finish on SIGTERM.
    const unsigned attempts = 200;
#else
    const unsigned attempts = 120;
#endif
    for (unsigned i = 0; i < attempts; i++) {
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
        int code = 0;
        pid_t status = waitpid(pid_, &code, WNOHANG);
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
                nbt_logf("host: display process does not answer; ended");
                shutdown();
            }
            return;
        }
        nbt_logf("host: display process ended (status %x); again in 3 s", unsigned(code));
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
    nbt_fs fs;
    if (storage(dir, &fs)) {
        (void)nbt_log_open(&fs, "display");
    }
    nbt_logf("display: profile %s", profile);
    kombi::Gate state(dir);
#ifdef NBT_KOMBI_PIP
    // Dedicated, platform-provisioned source. Never use the factory identity.
    const kombi::Endpoints local = {"160.48.199.120", "160.48.199.96", 30502, 30503, 30490};
    const bool j29 = !strcmp(profile, "j29");
    kombi::Screen surface(state);
    kombi::Pip device(state, surface, local, j29, dir);
#endif
    std::unique_ptr<Display> driver = profile[0] == '6' ? mostDisplay(profile) : ipDisplay(dir);
    bool videoProfile = !strncmp(profile, "6wb", 3);
#ifdef NBT_KOMBI_PIP
    if (j29 || !strcmp(profile, "g30")) {
        driver = pipDisplay(std::move(driver), state, device, j29);
        videoProfile = true;
    }
#endif
    char watch[256] = {};
    if (videoProfile && gui::appRecordPath(dir, "display", "kvideo", watch, sizeof(watch))) {
        return 2;
    }
    std::unique_ptr<VideoFrame> video;
    if (!driver) {
        nbt_logf("display: no connection to the car's bus");
        return 1;
    }
    uint64_t start = 0, next = 0, refresh = 0, leave = 0;
    if (nbt_monotonic_ms(&start)) {
        return 1;
    }
    nbt_hud_packet packet = nbt_hud_packet();
    packet.frame = nbt_hud_make(NBT_HUD_YIELD, start);
    Queue queue = Queue();
    int status = 0;
    Trace trace;
    bool warming = false;
    for (;;) {
        uint64_t now = 0;
        if (nbt_monotonic_ms(&now)) {
            break;
        }
        if (now >= refresh) {
            char current[24];
            if (!setting(dir, current) || strcmp(current, profile) ||
                gui::carDataWantWrite(dir, "display", now, route) ||
                (watch[0] && gui::appRecordWrite(dir, "display", "kvideo", now, "watch"))) {
                exiting = 1;
            }
            refresh = now + 800;
        }
        if (getppid() != parent) {
            exiting = 1;
        }
        if (now >= next || exiting) {
            unsigned mask = driver->capabilities();
            if ((mask & NBT_HUD_STREAM) && state.read() != kombi::Vehicle::Parked) {
                mask &= ~unsigned(NBT_HUD_STREAM);
            }
            selectFrame(dir, now, packet, mask, queue);
            const int navigation = routeStatus(dir);
            const bool idle = navigation == 0;
            // Silence at startup is not a takeover. Keep any interrupted end until
            // fresh data arrives, unless another writer or a live route takes over.
            warming = profile[0] != '6' && packet.frame.kind != NBT_HUD_YIELD && navigation <= 0 &&
                      now - start < 2000;
            if (now - start >= 2000) {
                trace.state(idle, mask, packet.frame.kind);
            }
            if (now - start < 2000 || !idle) {
                packet.frame = nbt_hud_make(NBT_HUD_YIELD, now);
            }
            if (packet.frame.kind == NBT_HUD_VIDEO &&
                !readVideo(queue.current, video, packet.frame, now)) {
                packet.frame = nbt_hud_make(NBT_HUD_CLEAR, now);
            }
            const bool yield = packet.frame.kind == NBT_HUD_YIELD;
            if (exiting && !yield) {
                packet.frame = nbt_hud_make(NBT_HUD_CLEAR, now);
            }
            const nbt_hud_frame f = nbt_hud_make(
                NBT_HUD_FEATURES, now, !yield && (mask & NBT_HUD_STREAM) ? driver->target() : 0,
                uint8_t(yield ? 0 : mask));
            if (gui::shmemWriteLine(features, reinterpret_cast<const char *>(&f), sizeof(f))) {
                break;
            }
            next = now + (packet.frame.kind == NBT_HUD_VIDEO ? 24 : 100);
        }
        const bool streaming = packet.frame.kind == NBT_HUD_VIDEO;
        if (!warming && !driver->tick(packet, now, streaming ? video->pixels : nullptr)) {
            status = 1;
            break;
        }
        if (!exiting) {
            leave = now + 800;
        } else if (driver->settled() || packet.frame.kind == NBT_HUD_YIELD || now >= leave) {
            break;
        }
        usleep(12000);
    }
    driver.reset();
    if (watch[0]) {
        unlink(watch);
    }
    unlink(features);
    unlink(want);
    return status;
}
} // namespace process
} // namespace nbt
