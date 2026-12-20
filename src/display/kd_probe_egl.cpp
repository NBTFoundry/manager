// SPDX-License-Identifier: MPL-2.0
/* The display probe's library side (kd_probe_api.hpp): the unit's NVIDIA libraries opened and
 * resolved, EGL described, a config chosen, a frame written through EGL_KHR_lock_surface. */
#include "kd_probe_api.hpp"

#include <dlfcn.h>
#include <stdio.h>
#include <string.h>

namespace nbt {
namespace display {
namespace kd {
namespace {

const unsigned kConfigsMax = 64;

/* `name` from `library` into `slot`; false, naming it in `why`, when it is missing. */
template <typename Function>
bool resolve(void *library, const char *name, Function &slot, char *why, size_t size) {
    void *symbol = library ? dlsym(library, name) : NULL;
    if (!symbol) {
        snprintf(why, size, "%s missing", name);
        return false;
    }
    memcpy(&slot, &symbol, sizeof(slot));
    return true;
}

void *open(const char *dir, const char *name, char *why, size_t size) {
    char path[256];
    if (snprintf(path, sizeof(path), "%s/%s", dir, name) >= static_cast<int>(sizeof(path))) {
        snprintf(why, size, "%s: path too long", name);
        return NULL;
    }
    void *library = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!library) {
        const char *error = dlerror();
        snprintf(why, size, "%s absent (%s)", path, error ? error : "no reason given");
    }
    return library;
}

/* Packs 8-bit red, green, blue into the locked surface's pixel. */
uint32_t pack(const ConfigInfo &config, const EGLint offset[3], unsigned red, unsigned green,
              unsigned blue) {
    const EGLint bits[3] = {config.red, config.green, config.blue};
    const unsigned value[3] = {red, green, blue};
    uint32_t pixel = 0;
    for (int i = 0; i < 3; ++i) {
        if (bits[i] > 0 && bits[i] <= 8 && offset[i] >= 0 && offset[i] + bits[i] <= 32) {
            pixel |= (value[i] >> (8 - bits[i])) << offset[i];
        }
    }
    return pixel;
}

} // namespace

bool load(Api &api, const char *dir, char *why, size_t size) {
    memset(&api, 0, sizeof(api));
    api.kd = open(dir, "libKD.so", why, size);
    api.egl = api.kd ? open(dir, "libEGL.so", why, size) : NULL;
    api.gles = api.egl ? open(dir, "libGLESv2_CM.so", why, size) : NULL;
    if (!api.gles) {
        unload(api);
        return false;
    }
    void *k = api.kd, *e = api.egl, *g = api.gles;
    const bool ok =
        resolve(k, "kdInitializeNV", api.kdInitializeNV, why, size) &&
        resolve(k, "kdGetDesktopNV", api.kdGetDesktopNV, why, size) &&
        resolve(k, "kdGetDesktopPropertyivNV", api.kdGetDesktopPropertyivNV, why, size) &&
        resolve(k, "kdReleaseDesktopNV", api.kdReleaseDesktopNV, why, size) &&
        resolve(k, "kdCreateWindow", api.kdCreateWindow, why, size) &&
        resolve(k, "kdSetWindowPropertyiv", api.kdSetWindowPropertyiv, why, size) &&
        resolve(k, "kdSetWindowPropertycv", api.kdSetWindowPropertycv, why, size) &&
        resolve(k, "kdRealizeWindow", api.kdRealizeWindow, why, size) &&
        resolve(k, "kdDestroyWindow", api.kdDestroyWindow, why, size) &&
        resolve(e, "eglGetDisplay", api.eglGetDisplay, why, size) &&
        resolve(e, "eglInitialize", api.eglInitialize, why, size) &&
        resolve(e, "eglTerminate", api.eglTerminate, why, size) &&
        resolve(e, "eglQueryString", api.eglQueryString, why, size) &&
        resolve(e, "eglGetConfigs", api.eglGetConfigs, why, size) &&
        resolve(e, "eglGetConfigAttrib", api.eglGetConfigAttrib, why, size) &&
        resolve(e, "eglBindAPI", api.eglBindAPI, why, size) &&
        resolve(e, "eglCreateContext", api.eglCreateContext, why, size) &&
        resolve(e, "eglDestroyContext", api.eglDestroyContext, why, size) &&
        resolve(e, "eglCreateWindowSurface", api.eglCreateWindowSurface, why, size) &&
        resolve(e, "eglDestroySurface", api.eglDestroySurface, why, size) &&
        resolve(e, "eglMakeCurrent", api.eglMakeCurrent, why, size) &&
        resolve(e, "eglSwapBuffers", api.eglSwapBuffers, why, size) &&
        resolve(e, "eglQuerySurface", api.eglQuerySurface, why, size) &&
        resolve(e, "eglGetError", api.eglGetError, why, size) &&
        resolve(e, "eglGetProcAddress", api.eglGetProcAddress, why, size) &&
        resolve(g, "glClearColor", api.glClearColor, why, size) &&
        resolve(g, "glClear", api.glClear, why, size) &&
        resolve(g, "glFinish", api.glFinish, why, size);
    if (!ok) {
        unload(api);
        return false;
    }
    // The lock-surface calls only through eglGetProcAddress (EGL 1.4 extensions).
    void *lock = api.eglGetProcAddress("eglLockSurfaceKHR");
    void *unlock = api.eglGetProcAddress("eglUnlockSurfaceKHR");
    if (lock && unlock) {
        memcpy(&api.eglLockSurfaceKHR, &lock, sizeof(lock));
        memcpy(&api.eglUnlockSurfaceKHR, &unlock, sizeof(unlock));
    }
    return true;
}

void unload(Api &api) {
    // The unit's libraries stay mapped: a driver's threads may outlive the calls.
    memset(&api, 0, sizeof(api));
}

bool configInfo(const Api &api, EGLDisplay display, EGLConfig config, ConfigInfo &info) {
    const EGLint names[] = {
        kEglConfigId,       kEglRedSize,      kEglGreenSize,     kEglBlueSize, kEglAlphaSize,
        kEglBufferSize,     kEglDepthSize,    kEglStencilSize,   kEglSamples,  kEglSurfaceType,
        kEglRenderableType, kEglConfigCaveat, kEglNativeVisualId};
    EGLint *const values[] = {&info.id,      &info.red,     &info.green,      &info.blue,
                              &info.alpha,   &info.buffer,  &info.depth,      &info.stencil,
                              &info.samples, &info.surface, &info.renderable, &info.caveat,
                              &info.visual};
    memset(&info, 0, sizeof(info));
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        if (!api.eglGetConfigAttrib(display, config, names[i], values[i])) {
            return false;
        }
    }
    return true;
}

int printInfo(const Api &api, EGLDisplay display, FILE *out) {
    const EGLint strings[] = {kEglVendor, kEglVersion, kEglClientApis, kEglExtensions};
    const char *labels[] = {"vendor", "version", "apis", "extensions"};
    for (size_t i = 0; i < 4; ++i) {
        const char *text = api.eglQueryString(display, strings[i]);
        fprintf(out, "EGL %s %s\n", labels[i], text ? text : "-");
    }
    fprintf(out, "EGL lock_surface %s\n", api.eglLockSurfaceKHR ? "yes" : "no");
    EGLConfig configs[kConfigsMax];
    EGLint count = 0;
    if (!api.eglGetConfigs(display, configs, kConfigsMax, &count) || count < 0) {
        fprintf(out, "CONFIGS none (EGL error 0x%x)\n", static_cast<unsigned>(api.eglGetError()));
        return -1;
    }
    unsigned windows = 0, lockable = 0;
    for (EGLint i = 0; i < count && i < static_cast<EGLint>(kConfigsMax); ++i) {
        ConfigInfo c;
        if (!configInfo(api, display, configs[i], c)) {
            fprintf(out, "CONFIG ? unreadable (EGL error 0x%x)\n",
                    static_cast<unsigned>(api.eglGetError()));
            continue;
        }
        windows += c.window();
        lockable += c.window() && c.lockable();
        fprintf(out,
                "CONFIG %d rgba=%d%d%d%d buffer=%d depth=%d stencil=%d samples=%d surface=0x%x "
                "renderable=0x%x caveat=0x%x visual=%d window=%d lock=%d es2=%d\n",
                c.id, c.red, c.green, c.blue, c.alpha, c.buffer, c.depth, c.stencil, c.samples,
                static_cast<unsigned>(c.surface), static_cast<unsigned>(c.renderable),
                static_cast<unsigned>(c.caveat), c.visual, c.window(), c.lockable(), c.es2());
    }
    fprintf(out, "CONFIGS %d window=%u lock=%u\n", count, windows, lockable);
    return count;
}

EGLConfig chooseConfig(const Api &api, EGLDisplay display, EGLint wanted, bool lock,
                       ConfigInfo &info) {
    EGLConfig configs[kConfigsMax];
    EGLint count = 0;
    if (!api.eglGetConfigs(display, configs, kConfigsMax, &count)) {
        return NULL;
    }
    EGLConfig chosen = NULL;
    for (EGLint i = 0; i < count && i < static_cast<EGLint>(kConfigsMax); ++i) {
        ConfigInfo c;
        if (!configInfo(api, display, configs[i], c) || !c.window()) {
            continue;
        }
        // Drawn to somehow: GLES 2 renders to it or it locks; locks when the gradient needs it.
        const bool fits =
            (!wanted || c.id == wanted) && (!lock || c.lockable()) && (c.es2() || c.lockable());
        if (fits && (!chosen || (!info.es2() && c.es2()))) {
            chosen = configs[i];
            info = c;
        }
    }
    return chosen;
}

bool drawLocked(const Api &api, EGLDisplay display, EGLSurface surface, const ConfigInfo &config,
                int width, int height, long frame, char *why, size_t size) {
    const EGLint hint[] = {kEglLockUsageHint, kEglWriteSurfaceBit, kEglNone};
    if (!api.eglLockSurfaceKHR || !api.eglLockSurfaceKHR(display, surface, hint)) {
        snprintf(why, size, "lock (EGL error 0x%x)", static_cast<unsigned>(api.eglGetError()));
        return false;
    }
    EGLint pointer = 0, pitch = 0, offset[3] = {-1, -1, -1};
    const bool queried = api.eglQuerySurface(display, surface, kEglBitmapPointer, &pointer) &&
                         api.eglQuerySurface(display, surface, kEglBitmapPitch, &pitch) &&
                         api.eglQuerySurface(display, surface, kEglBitmapRedOffset, &offset[0]) &&
                         api.eglQuerySurface(display, surface, kEglBitmapGreenOffset, &offset[1]) &&
                         api.eglQuerySurface(display, surface, kEglBitmapBlueOffset, &offset[2]);
    // A 32-bit unit: the bitmap's address fits the EGLint the extension returns it in.
    unsigned char *pixels =
        reinterpret_cast<unsigned char *>(static_cast<uintptr_t>(static_cast<uint32_t>(pointer)));
    const int bytes = config.buffer == 16 ? 2 : config.buffer == 32 ? 4 : 0;
    bool ok = queried && pixels && bytes && width > 0 && height > 0 && width <= 4096 &&
              height <= 4096 && pitch >= width * bytes;
    if (!ok) {
        snprintf(why, size, "bitmap (pointer %s, pitch %d, %d-bit pixels)", pixels ? "set" : "none",
                 static_cast<int>(pitch), static_cast<int>(config.buffer));
    } else {
        // One row, then copied to every row: what the manager's frame copy costs.
        unsigned char row[4096 * 4];
        for (int x = 0; x < width; ++x) {
            const unsigned v = static_cast<unsigned>((x * 255 / width + frame * 8) & 255);
            const uint32_t pixel =
                frame < 0 ? pack(config, offset, 255, 0, 0) : pack(config, offset, v, 255 - v, 96);
            const uint16_t half = static_cast<uint16_t>(pixel);
            memcpy(row + x * bytes, bytes == 4 ? static_cast<const void *>(&pixel) : &half,
                   static_cast<size_t>(bytes));
        }
        for (int y = 0; y < height; ++y) {
            memcpy(pixels + static_cast<size_t>(y) * static_cast<size_t>(pitch), row,
                   static_cast<size_t>(width * bytes));
        }
    }
    if (!api.eglUnlockSurfaceKHR(display, surface) && ok) {
        snprintf(why, size, "unlock (EGL error 0x%x)", static_cast<unsigned>(api.eglGetError()));
        ok = false;
    }
    return ok;
}

} // namespace kd
} // namespace display
} // namespace nbt
