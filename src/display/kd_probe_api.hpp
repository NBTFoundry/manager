// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_DISPLAY_KD_PROBE_API_HPP
#define NBT_DISPLAY_KD_PROBE_API_HPP

/* What the display probe (kd_probe.cpp) calls in the original NBT's NVIDIA OpenKODE, EGL and
 * GLES libraries, resolved with dlsym from the unit's own files, never linked: the Khronos
 * signatures, and the NVIDIA ones as the firmware's own clients call them
 * (docs/original-nbt.md). */
#include <stdint.h>
#include <stdio.h>

namespace nbt {
namespace display {
namespace kd {

typedef int32_t EGLint;
typedef unsigned EGLBoolean;
typedef void *EGLDisplay;
typedef void *EGLConfig;
typedef void *EGLContext;
typedef void *EGLSurface;
typedef void *NativeWindow;
typedef int32_t KDint;

enum {
    kEglSuccess = 0x3000,
    kEglBadSurface = 0x300D,
    kEglBufferSize = 0x3020,
    kEglAlphaSize = 0x3021,
    kEglBlueSize = 0x3022,
    kEglGreenSize = 0x3023,
    kEglRedSize = 0x3024,
    kEglDepthSize = 0x3025,
    kEglStencilSize = 0x3026,
    kEglConfigCaveat = 0x3027,
    kEglConfigId = 0x3028,
    kEglNativeVisualId = 0x302E,
    kEglSamples = 0x3031,
    kEglSurfaceType = 0x3033,
    kEglNone = 0x3038,
    kEglRenderableType = 0x3040,
    kEglVendor = 0x3053,
    kEglVersion = 0x3054,
    kEglExtensions = 0x3055,
    kEglHeight = 0x3056,
    kEglWidth = 0x3057,
    kEglClientApis = 0x308D,
    kEglContextClientVersion = 0x3098,
    kEglOpenGlEsApi = 0x30A0,
    kEglWindowBit = 0x0004,
    kEglOpenGlEs2Bit = 0x0004,
    // EGL_KHR_lock_surface
    kEglLockSurfaceBit = 0x0080,
    kEglWriteSurfaceBit = 0x0002,
    kEglLockUsageHint = 0x30C5,
    kEglBitmapPointer = 0x30C6,
    kEglBitmapPitch = 0x30C7,
    kEglBitmapRedOffset = 0x30C9,
    kEglBitmapGreenOffset = 0x30CA,
    kEglBitmapBlueOffset = 0x30CB,
    kEglBitmapAlphaOffset = 0x30CC,
    kGlColorBufferBit = 0x4000,
    // OpenKODE window properties; NVIDIA's desktop size
    kKdWindowSize = 0x42,
    kKdWindowCaption = 0x45,
    kKdDesktopSize = 0xFC
};

struct Api {
    void *kd, *egl, *gles;
    KDint (*kdInitializeNV)();
    void *(*kdGetDesktopNV)(const char *name, void *user);
    KDint (*kdGetDesktopPropertyivNV)(void *desktop, KDint name, KDint *value);
    KDint (*kdReleaseDesktopNV)(void *desktop);
    void *(*kdCreateWindow)(EGLDisplay display, EGLConfig config, void *user);
    KDint (*kdSetWindowPropertyiv)(void *window, KDint name, const KDint *value);
    KDint (*kdSetWindowPropertycv)(void *window, KDint name, const char *value);
    KDint (*kdRealizeWindow)(void *window, NativeWindow *native);
    KDint (*kdDestroyWindow)(void *window);
    EGLDisplay (*eglGetDisplay)(void *native);
    EGLBoolean (*eglInitialize)(EGLDisplay display, EGLint *major, EGLint *minor);
    EGLBoolean (*eglTerminate)(EGLDisplay display);
    const char *(*eglQueryString)(EGLDisplay display, EGLint name);
    EGLBoolean (*eglGetConfigs)(EGLDisplay display, EGLConfig *configs, EGLint size, EGLint *n);
    EGLBoolean (*eglGetConfigAttrib)(EGLDisplay display, EGLConfig config, EGLint name,
                                     EGLint *value);
    EGLBoolean (*eglBindAPI)(unsigned api);
    EGLContext (*eglCreateContext)(EGLDisplay display, EGLConfig config, EGLContext share,
                                   const EGLint *attributes);
    EGLBoolean (*eglDestroyContext)(EGLDisplay display, EGLContext context);
    EGLSurface (*eglCreateWindowSurface)(EGLDisplay display, EGLConfig config, NativeWindow native,
                                         const EGLint *attributes);
    EGLBoolean (*eglDestroySurface)(EGLDisplay display, EGLSurface surface);
    EGLBoolean (*eglMakeCurrent)(EGLDisplay display, EGLSurface draw, EGLSurface read,
                                 EGLContext context);
    EGLBoolean (*eglSwapBuffers)(EGLDisplay display, EGLSurface surface);
    EGLBoolean (*eglQuerySurface)(EGLDisplay display, EGLSurface surface, EGLint name,
                                  EGLint *value);
    EGLint (*eglGetError)();
    void *(*eglGetProcAddress)(const char *name);
    // Through eglGetProcAddress: NULL without EGL_KHR_lock_surface.
    EGLBoolean (*eglLockSurfaceKHR)(EGLDisplay display, EGLSurface surface,
                                    const EGLint *attributes);
    EGLBoolean (*eglUnlockSurfaceKHR)(EGLDisplay display, EGLSurface surface);
    void (*glClearColor)(float red, float green, float blue, float alpha);
    void (*glClear)(unsigned mask);
    void (*glFinish)();
};

/* A config's attributes as the probe prints and chooses them. */
struct ConfigInfo {
    EGLint id, red, green, blue, alpha, buffer, depth, stencil, samples, surface, renderable,
        caveat, visual;
    bool window() const {
        return (surface & kEglWindowBit) != 0;
    }
    bool lockable() const {
        return (surface & kEglLockSurfaceBit) != 0;
    }
    bool es2() const {
        return (renderable & kEglOpenGlEs2Bit) != 0;
    }
};

/* Opens the three libraries in `dir` (the unit's /lib) and resolves every call; false, with
 * the reason in `why`, when one is missing. Closed by unload(). */
bool load(Api &api, const char *dir, char *why, size_t size);
void unload(Api &api);
/* EGL's strings and every config, one line each; the number of configs, or -1. */
int printInfo(const Api &api, EGLDisplay display, FILE *out);
bool configInfo(const Api &api, EGLDisplay display, EGLConfig config, ConfigInfo &info);
/* The config the window uses: a window config, `wanted` (an id) if given, lockable when `lock`,
 * drawn to by GLES 2 or the lock, preferring GLES 2; NULL when none fits. */
EGLConfig chooseConfig(const Api &api, EGLDisplay display, EGLint wanted, bool lock,
                       ConfigInfo &info);
/* One locked frame: a horizontal gradient shifted by `frame`, or plain red when `frame` < 0,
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
          context_(NULL), window_(NULL), surface_(NULL), config_(), shown_(false), width_(1280),
          height_(480) {
    }
    /* NULL when every step asked for was done, else the failed step; `why` its detail. */
    const char *run(char *why, size_t size);
    void cleanup();

private:
    bool waitUntil(uint64_t endMs);
    const char *window(char *why, size_t size);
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
    int width_, height_;
};

} // namespace kd
} // namespace display
} // namespace nbt

#endif
