// SPDX-License-Identifier: MPL-2.0
/* The original NBT's display probe (launcher --display-probe, docs/original-nbt.md): what its
 * NVIDIA OpenKODE/EGL stack offers, then on request a window of ours on a private WAL id,
 * filled red, and a moving gradient drawn by the CPU through EGL_KHR_lock_surface. Careful
 * with a stack that third-party clients have crashed: the libraries opened at run time, never
 * linked; kdInitializeNV first; nothing changed in WAL without --show; everything made or
 * changed undone on every way out; a soft deadline, and a hard one should a call never return
 * (the SDK's KdDeadline, as the GUI's screen). */
#include "nbt/display/kd_probe.hpp"

#include "kd_probe_api.hpp"
#include "nbt/core/system.hpp"

#include <errno.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

namespace nbt {
namespace display {
namespace kd {

namespace {

enum { kDone = 0, kFailed = 1, kUnavailable = 2, kTimeout = 3, kUsage = 64 };
const unsigned kGraceS = 5;
volatile sig_atomic_t stopFlag = 0;

void onStop(int) {
    stopFlag = 1;
}

/* On the deadline's thread, before it ends the probe with kTimeout: `context` is the output. */
void onHardDeadline(void *context, const char *, unsigned) {
    static const char line[] = "RESULT TIMEOUT a display call did not return\n";
    ssize_t ignored = write(fileno(static_cast<FILE *>(context)), line, sizeof(line) - 1);
    (void)ignored;
}

bool number(const char *text, long low, long high, unsigned &out) {
    char *end = NULL;
    errno = 0;
    const long value = text ? strtol(text, &end, 10) : 0;
    out = static_cast<unsigned>(value);
    return text && !errno && end != text && !*end && value >= low && value <= high;
}

/* NULL, or what is wrong with the options. */
const char *parse(int count, char **args, Options &o) {
    o.window = o.show = false;
    o.id = 4752; // 0x1290, the manager's surface number on Evo
    o.config = 0;
    o.holdS = 3;
    o.gradientS = 0;
    o.timeoutS = 10;
    for (int i = 0; i < count; ++i) {
        const char *value = i + 1 < count ? args[i + 1] : NULL;
        if (!strcmp(args[i], "--window") || !strcmp(args[i], "--show")) {
            o.window = true;
            o.show = o.show || !strcmp(args[i], "--show");
            continue;
        }
        // Private ids only: above the firmware's (HMI 0x100 ... VIDEO 0x41d), below automatic ones.
        const bool ok = !strcmp(args[i], "--id")         ? number(value, 0x1000, 0x7ffffff, o.id)
                        : !strcmp(args[i], "--config")   ? number(value, 1, 0x7fffffff, o.config)
                        : !strcmp(args[i], "--hold")     ? number(value, 0, 60, o.holdS)
                        : !strcmp(args[i], "--gradient") ? number(value, 1, 60, o.gradientS)
                        : !strcmp(args[i], "--timeout")  ? number(value, 1, 120, o.timeoutS)
                                                         : false;
        if (!ok) {
            return value ? "invalid option or value" : "invalid option";
        }
        ++i;
    }
    o.window = o.window || o.gradientS || o.config;
    return NULL;
}

} // namespace

bool stopAsked() {
    return stopFlag != 0;
}

uint64_t nowMs() {
    const core::Result<uint64_t> now = core::monotonicMs();
    return now.get() ? now.value() : 0;
}

#ifdef NBT_TESTING
const char *testPath(const char *name, const char *path) {
    return getenv(name) ? getenv(name) : path;
}
#endif

} // namespace kd

int displayProbeMain(int count, char **args, FILE *out) {
    using namespace kd;
    setvbuf(out, NULL, _IOLBF, 0); // each line out at once: a hard deadline keeps them
    Options o;
    const char *wrong = parse(count, args, o);
    if (wrong) {
        fprintf(out,
                "RESULT USAGE %s; --display-probe [--window] [--show] [--id N] "
                "[--config N] [--hold S] [--gradient S] [--timeout S]\n",
                wrong);
        return kUsage;
    }
    struct sigaction action;
    memset(&action, 0, sizeof(action));
    sigemptyset(&action.sa_mask);
    action.sa_handler = onStop;
    (void)sigaction(SIGTERM, &action, NULL);
    (void)sigaction(SIGINT, &action, NULL);
    (void)sigaction(SIGHUP, &action, NULL);
    action.sa_handler = SIG_IGN;
    (void)sigaction(SIGPIPE, &action, NULL);
    fprintf(out, "DISPLAY_PROBE 1 window=%d show=%d id=%u gradient=%u timeout=%u\n", o.window,
            o.show, o.id, o.gradientS, o.timeoutS);
    // From here a call that never returns ends the probe (onHardDeadline): the libraries'
    // own start-up too.
    app::KdDeadline deadline;
    if (!deadline.start(onHardDeadline, out, kTimeout)) {
        fprintf(out, "RESULT FAILED deadline: no thread\n");
        return kFailed;
    }
    deadline.arm("the display probe", (o.timeoutS + kGraceS) * 1000u);
    Api api;
    char why[160] = "";
    if (!load(api, NBT_KD_PATH("NBT_TEST_DISPLAY_LIBS", "/lib"), why, sizeof(why))) {
        deadline.stop();
        fprintf(out, "RESULT UNAVAILABLE %s\n", why);
        return kUnavailable;
    }
    int status = kDone;
    {
        Probe probe(api, o, out);
        const char *failed = probe.run(why, sizeof(why));
        probe.cleanup();
        if (failed) {
            fprintf(out, "RESULT FAILED %s: %s\n", failed, why);
            status = kFailed;
        } else {
            fprintf(out, "RESULT %s\n", kd::stopAsked() ? "STOPPED" : "OK");
        }
    }
    deadline.stop();
    unload(api);
    return status;
}

} // namespace display
} // namespace nbt
