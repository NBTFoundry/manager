// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_DISPLAY_KD_PROBE_API_HPP
#define NBT_DISPLAY_KD_PROBE_API_HPP

/* The display probe's own parts (kd_probe.cpp): its options, its steps and what it prints. The
 * original NBT's NVIDIA OpenKODE and EGL libraries, their configs and locked frames are the
 * SDK's (nbt/app/video_kd.hpp), shared with the GUI's screen. */
#include "nbt/app/video_kd.hpp"

#include <stdint.h>
#include <stdio.h>

namespace nbt {
namespace display {
namespace kd {

using namespace app::kd; // the SDK's Api, ConfigInfo, constants and calls

/* EGL's strings and every config, one line each; the number of configs, or -1. */
int printInfo(const Api &api, EGLDisplay display, FILE *out);
/* Plain colours for drawLocked. */
enum Fill { FillRed = -1, FillYellow = -2, FillCyan = -3, FillGreen = -4 };
/* One locked frame: a horizontal gradient shifted by `frame`, or a Fill when `frame` < 0,
 * written through EGL_KHR_lock_surface. False, with the step in `why`, on an EGL refusal. */
bool drawLocked(const Api &api, EGLDisplay display, EGLSurface surface, const ConfigInfo &config,
                int width, int height, long frame, char *why, size_t size);

/* The probe's options (kd_probe.cpp parses them); a window with --show, --config, --gradient. */
struct Options {
    bool window, show;
    unsigned id, config, holdS, gradientS, timeoutS;
};

/* True once SIGTERM, SIGINT or SIGHUP asked the probe to stop. */
bool stopAsked();
uint64_t nowMs();
/* `path`; in test builds the environment's `name` when set (release builds name none). */
#ifdef NBT_TESTING
const char *testPath(const char *name, const char *path);
#define NBT_KD_PATH(name, path) testPath(name, path)
#else
#define NBT_KD_PATH(name, path) (path)
#endif

/* The probe's steps (kd_probe_window.cpp): EGL described, then the window asked for, and what
 * it made or changed, undone by cleanup() on every way out. */
class Probe {
public:
    Probe(const Api &api, const Options &o, FILE *out)
        : api_(api), o_(o), out_(out), deadlineMs_(nowMs() + o.timeoutS * 1000u), display_(NULL),
          context_(NULL), window_(NULL), surface_(NULL), config_(), shown_(false),
          notPosted_(false), width_(1280), height_(480) {
    }
    /* NULL when every step asked for was done, else the failed step; `why` its detail. */
    const char *run(char *why, size_t size);
    void cleanup();

private:
    bool waitUntil(uint64_t endMs);
    const char *window(char *why, size_t size);
    /* The KD window and its surface of config_ (`config`), `attributes` the surface's. */
    const char *open(EGLConfig config, const EGLint *attributes, char *why, size_t size);
    void closeWindow();
    void show();
    /* Other ways to post a locked frame the driver would not swap, one line each
     * (kd_probe_post.cpp; Manager #21). */
    void tryPosting();
    void tryCurrent(const char *name, EGLContext context, Fill fill);
    void trySingleBuffer(EGLConfig config);
    void tryGles(EGLConfig config);
    EGLConfig configOf(EGLint id, bool gles, ConfigInfo &info);
    const char *red(char *why, size_t size);
    bool swap();
    int tool(const char *a, const char *b, const char *c);
    void gradient(char *why, size_t size, const char *&failed);

    const Api &api_;
    const Options &o_;
    FILE *out_;
    uint64_t deadlineMs_;
    EGLDisplay display_;
    EGLContext context_;
    void *window_;
    EGLSurface surface_;
    ConfigInfo config_;
    bool shown_;
    bool notPosted_; // the lock worked, the swap was refused
    int width_, height_;
};

} // namespace kd
} // namespace display
} // namespace nbt

#endif
