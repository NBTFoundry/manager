// SPDX-License-Identifier: MPL-2.0
/* The display probe's steps (kd_probe_api.hpp): the unit's EGL described, a KD window on a
 * private WAL id realized and filled red, shown through WalControl with --show, then a CPU-drawn
 * gradient through EGL_KHR_lock_surface; everything undone by cleanup(). */
#include "kd_probe_api.hpp"

#include "nbt/process/child_spawn.hpp"

#include <errno.h>
#include <signal.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

extern "C" char **environ;

namespace nbt {
namespace display {
namespace kd {
namespace {

const unsigned kFrameMs = 33, kToolMs = 3000;

} // namespace

bool Probe::waitUntil(uint64_t endMs) {
    while (!stopAsked() && nowMs() < endMs && nowMs() < deadlineMs_) {
        usleep(20000);
    }
    return !stopAsked() && nowMs() < deadlineMs_;
}

/* WalControl with three arguments, at most kToolMs: its exit status, or -1. */
int Probe::tool(const char *a, const char *b, const char *c) {
    char *argv[] = {
        const_cast<char *>(NBT_KD_PATH("NBT_TEST_WAL_CONTROL", "/opt/sys/bin/WalControl")),
        const_cast<char *>(a), const_cast<char *>(b), const_cast<char *>(c), NULL};
    const int fds[3] = {-1, -1, -1};
    pid_t pid = 0;
    if (process::spawnChild(argv[0], argv, environ, fds, 3, &pid)) {
        fprintf(out_, "WAL %s %s %s -> not run\n", a, b, c);
        return -1;
    }
    int status = 0;
    const uint64_t endMs = nowMs() + kToolMs;
    pid_t done = 0;
    while ((done = waitpid(pid, &status, WNOHANG)) == 0 && nowMs() < endMs) {
        usleep(20000);
    }
    if (done == 0) {
        (void)kill(pid, SIGKILL);
        (void)waitpid(pid, &status, 0);
        return -1;
    }
    const int result = done > 0 && WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    fprintf(out_, "WAL %s %s %s -> %d\n", a, b, c, result);
    return result;
}

bool Probe::swap() {
    if (api_.eglSwapBuffers(display_, surface_)) {
        return true;
    }
    // A lockable surface that wants its context current to be posted: current for the swap.
    return context_ && api_.eglMakeCurrent(display_, surface_, surface_, context_) &&
           api_.eglSwapBuffers(display_, surface_) &&
           api_.eglMakeCurrent(display_, NULL, NULL, NULL);
}

const char *Probe::window(char *why, size_t size) {
    if (access(NBT_KD_PATH("NBT_TEST_WAL_DEVICE", "/dev/WAL"), F_OK)) {
        snprintf(why, size, "no WAL server (/dev/WAL)");
        return "window";
    }
    EGLConfig config = choose_config(api_, display_, static_cast<EGLint>(o_.config),
                                     o_.gradientS > 0, true, config_);
    if (!config) {
        snprintf(why, size, "no window config%s", o_.gradientS ? " with lock surface" : "");
        return "config";
    }
    // Before a window exists: on NBT_L15184A one on such a config ended in a GPU fault and a
    // restart of the unit (Manager #21). A config named with --config is its caller's choice.
    if (!o_.config && config_.lockable() && config_.renderable == 0) {
        snprintf(why, size, "lockable config %d has no client API", config_.id);
        notPosted_ = true;
        return "config";
    }
    const char *failed = open(config, NULL, why, size);
    if (failed) {
        return failed;
    }
    const EGLint es2[] = {kEglContextClientVersion, 2, kEglNone};
    if (config_.es2() && api_.eglBindAPI(kEglOpenGlEsApi)) {
        context_ = api_.eglCreateContext(display_, config, NULL, es2);
    }
    return NULL;
}

const char *Probe::open(EGLConfig config, const EGLint *attributes, char *why, size_t size) {
    char caption[16];
    snprintf(caption, sizeof(caption), "%u", o_.id);
    const KDint size2[2] = {width_, height_};
    window_ = api_.kdCreateWindow(display_, config, NULL);
    NativeWindow native = NULL;
    if (!window_ || api_.kdSetWindowPropertycv(window_, kKdWindowCaption, caption) ||
        api_.kdSetWindowPropertyiv(window_, kKdWindowSize, size2) ||
        api_.kdRealizeWindow(window_, &native)) {
        snprintf(why, size, "KD window %s", window_ ? "not realized" : "not created");
        return "window";
    }
    surface_ = api_.eglCreateWindowSurface(display_, config, native, attributes);
    EGLint w = 0, h = 0;
    if (!surface_ || !api_.eglQuerySurface(display_, surface_, kEglWidth, &w) ||
        !api_.eglQuerySurface(display_, surface_, kEglHeight, &h)) {
        snprintf(why, size, "EGL error 0x%x", static_cast<unsigned>(api_.eglGetError()));
        return "surface";
    }
    fprintf(out_, "WINDOW %u config=%d size=%dx%d surface=%dx%d\n", o_.id, config_.id, width_,
            height_, w, h);
    width_ = w > 0 && w <= 4096 ? w : width_;
    height_ = h > 0 && h <= 4096 ? h : height_;
    return NULL;
}

void Probe::show() {
    if (!o_.show) {
        return;
    }
    shown_ = true; // put back in cleanup() whatever these did
    char id[16];
    snprintf(id, sizeof(id), "%u", o_.id);
    (void)tool(id, "visible", "1");
    (void)tool("zorder", id, "0");
}

const char *Probe::red(char *why, size_t size) {
    const uint64_t startMs = nowMs();
    const bool byGl = context_ && api_.eglMakeCurrent(display_, surface_, surface_, context_);
    if (byGl) {
        api_.glClearColor(1.0f, 0.0f, 0.0f, 1.0f);
        api_.glClear(kGlColorBufferBit);
        api_.glFinish();
    } else if (!drawLocked(api_, display_, surface_, config_, width_, height_, FillRed, why,
                           size)) {
        return "red";
    }
    const bool swapped = byGl ? api_.eglSwapBuffers(display_, surface_) != 0 : swap();
    if (byGl) {
        (void)api_.eglMakeCurrent(display_, NULL, NULL, NULL); // the lock needs it released
    }
    if (!swapped) {
        snprintf(why, size, "swap (EGL error 0x%x)", static_cast<unsigned>(api_.eglGetError()));
        notPosted_ = !byGl;
        return "red";
    }
    fprintf(out_, "RED %s %llu ms\n", byGl ? "glclear" : "lock",
            static_cast<unsigned long long>(nowMs() - startMs));
    show();
    return NULL;
}

void Probe::gradient(char *why, size_t size, const char *&failed) {
    struct rusage before, after;
    (void)getrusage(RUSAGE_SELF, &before);
    const uint64_t startMs = nowMs(), endMs = startMs + o_.gradientS * 1000u;
    uint64_t total = 0, worst = 0;
    uint64_t frames = 0;
    while (!stopAsked() && nowMs() < endMs && nowMs() < deadlineMs_) {
        const uint64_t frameMs = nowMs();
        if (!drawLocked(api_, display_, surface_, config_, width_, height_,
                        static_cast<long>(frames), why, size) ||
            !swap()) {
            if (!why[0]) {
                snprintf(why, size, "swap (EGL error 0x%x)",
                         static_cast<unsigned>(api_.eglGetError()));
            }
            failed = "gradient";
            break;
        }
        const uint64_t spent = nowMs() - frameMs;
        total += spent;
        worst = spent > worst ? spent : worst;
        ++frames;
        (void)waitUntil(startMs + frames * kFrameMs);
    }
    (void)getrusage(RUSAGE_SELF, &after);
    const uint64_t wallMs = nowMs() - startMs;
    const uint64_t cpuMs =
        static_cast<uint64_t>((after.ru_utime.tv_sec - before.ru_utime.tv_sec) * 1000 +
                              (after.ru_utime.tv_usec - before.ru_utime.tv_usec) / 1000 +
                              (after.ru_stime.tv_sec - before.ru_stime.tv_sec) * 1000 +
                              (after.ru_stime.tv_usec - before.ru_stime.tv_usec) / 1000);
    fprintf(out_,
            "GRADIENT %llu frames in %llu ms, %llu fps; frame %llu ms avg, %llu ms max; "
            "CPU %llu%% (%d-bit pixels)\n",
            static_cast<unsigned long long>(frames), static_cast<unsigned long long>(wallMs),
            static_cast<unsigned long long>(wallMs ? frames * 1000u / wallMs : 0),
            static_cast<unsigned long long>(frames ? total / frames : 0),
            static_cast<unsigned long long>(worst),
            static_cast<unsigned long long>(wallMs ? cpuMs * 100u / wallMs : 0), config_.buffer);
}

const char *Probe::run(char *why, size_t size) {
    // kdInitializeNV before any other call: EGL without it faulted in NVIDIA's library.
    fprintf(out_, "KD init %d\n", static_cast<int>(initialize(api_)));
    if (desktop_size(api_, &width_, &height_)) {
        fprintf(out_, "DESKTOP %dx%d\n", width_, height_);
    } else {
        fprintf(out_, "DESKTOP unknown; %dx%d assumed\n", width_, height_);
    }
    EGLint major = 0, minor = 0;
    display_ = api_.eglGetDisplay(NULL);
    if (!display_ || !api_.eglInitialize(display_, &major, &minor)) {
        snprintf(why, size, "EGL error 0x%x", static_cast<unsigned>(api_.eglGetError()));
        display_ = NULL;
        return "egl";
    }
    fprintf(out_, "EGL init %d.%d\n", major, minor);
    (void)printInfo(api_, display_, out_);
    if (!o_.window || stopAsked()) {
        return NULL;
    }
    const char *failed = window(why, size);
    failed = failed ? failed : red(why, size);
    if (failed) {
        if (notPosted_) {
            tryGles();
        }
        return failed;
    }
    if (o_.gradientS) {
        gradient(why, size, failed);
    } else if (waitUntil(nowMs() + o_.holdS * 1000u)) {
        fprintf(out_, "HOLD %u s\n", o_.holdS);
    }
    return failed;
}

void Probe::cleanup() {
    if (shown_) { // hidden, and the z it had: the low 16 bits of its id
        char id[16], z[16];
        snprintf(id, sizeof(id), "%u", o_.id);
        snprintf(z, sizeof(z), "%u", o_.id & 0xffffu);
        (void)tool(id, "visible", "0");
        (void)tool("zorder", id, z);
    }
    closeWindow();
    if (display_) {
        fprintf(out_, "CLEANUP display %s\n", api_.eglTerminate(display_) ? "ok" : "failed");
    }
    display_ = NULL;
    shown_ = false;
}

void Probe::closeWindow() {
    if (display_) {
        (void)api_.eglMakeCurrent(display_, NULL, NULL, NULL);
    }
    if (surface_) {
        fprintf(out_, "CLEANUP surface %s\n",
                api_.eglDestroySurface(display_, surface_) ? "ok" : "failed");
    }
    if (context_) {
        fprintf(out_, "CLEANUP context %s\n",
                api_.eglDestroyContext(display_, context_) ? "ok" : "failed");
    }
    if (window_) {
        fprintf(out_, "CLEANUP window %s\n", api_.kdDestroyWindow(window_) ? "failed" : "ok");
    }
    surface_ = context_ = window_ = NULL;
}

} // namespace kd
} // namespace display
} // namespace nbt
