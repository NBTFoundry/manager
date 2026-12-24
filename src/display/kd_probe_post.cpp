// SPDX-License-Identifier: MPL-2.0
/* The display probe's other ways to show a frame (kd_probe_api.hpp), tried when a frame was
 * drawn through EGL_KHR_lock_surface and eglSwapBuffers then refused it. An NBT with software
 * NBT_L15184A (Manager #21) has one lockable config, which no client API can render to, and
 * answers EGL_BAD_SURFACE without a current context. Each way has its colour, so whoever
 * watches the screen can say which one showed. */
#include "kd_probe_api.hpp"

#include <dlfcn.h>
#include <string.h>

namespace nbt {
namespace display {
namespace kd {
namespace {

const unsigned kLookMs = 1500;
const EGLint kEglRenderBuffer = 0x3086, kEglSingleBuffer = 0x3085;
const unsigned kGlRenderer = 0x1F01, kGlVersion = 0x1F02, kGlExtensions = 0x1F03,
               kGlBinaryFormats = 0x8DF9, kGlShaderCompiler = 0x8DFA;

/* "ok", or the error EGL gives. */
const char *outcome(const Api &api, bool ok, char (&text)[16]) {
    if (ok) {
        snprintf(text, sizeof(text), "ok");
    } else {
        snprintf(text, sizeof(text), "0x%x", static_cast<unsigned>(api.eglGetError()));
    }
    return text;
}

} // namespace

EGLConfig Probe::configOf(EGLint id, bool gles, ConfigInfo &info) {
    EGLConfig configs[64];
    EGLint count = 0;
    if (!api_.eglGetConfigs(display_, configs, 64, &count)) {
        return NULL;
    }
    EGLConfig found = NULL;
    for (EGLint i = 0; i < count && i < 64; ++i) {
        ConfigInfo c;
        if (!config_info(api_, display_, configs[i], c) || !c.window()) {
            continue;
        }
        // The plainest for GLES: no depth, no alpha.
        const bool fits =
            gles ? c.es2() && (!found || c.depth + c.alpha < info.depth + info.alpha) : c.id == id;
        if (fits) {
            found = configs[i];
            info = c;
        }
    }
    return found;
}

void Probe::tryCurrent(const char *name, EGLContext context, Fill fill) {
    char why[160] = "", current[16], swapped[16];
    if (!drawLocked(api_, display_, surface_, config_, width_, height_, fill, why, sizeof(why))) {
        fprintf(out_, "TRY %s: %s\n", name, why);
        return;
    }
    const bool bound = api_.eglMakeCurrent(display_, surface_, surface_, context) != 0;
    outcome(api_, bound, current);
    outcome(api_, api_.eglSwapBuffers(display_, surface_) != 0, swapped);
    fprintf(out_, "TRY %s: current %s, swap %s\n", name, current, swapped);
    (void)api_.eglMakeCurrent(display_, NULL, NULL, NULL);
    (void)waitUntil(nowMs() + kLookMs);
}

void Probe::trySingleBuffer(EGLConfig config) {
    closeWindow();
    const EGLint single[] = {kEglRenderBuffer, kEglSingleBuffer, kEglNone};
    char why[160] = "";
    const char *failed = open(config, single, why, sizeof(why));
    if (!failed && !drawLocked(api_, display_, surface_, config_, width_, height_, FillGreen, why,
                               sizeof(why))) {
        failed = "lock";
    }
    if (failed) {
        fprintf(out_, "TRY green, single buffer: %s %s\n", failed, why);
        return;
    }
    EGLint buffer = 0;
    (void)api_.eglQuerySurface(display_, surface_, kEglRenderBuffer, &buffer);
    show();
    fprintf(out_, "TRY green, single buffer: drawn, render buffer 0x%x\n",
            static_cast<unsigned>(buffer));
    (void)waitUntil(nowMs() + kLookMs);
}

void Probe::tryGles(EGLConfig config) {
    closeWindow();
    char why[160] = "", current[16], swapped[16];
    const char *failed = open(config, NULL, why, sizeof(why));
    const EGLint es2[] = {kEglContextClientVersion, 2, kEglNone};
    context_ = failed || !api_.eglBindAPI(kEglOpenGlEsApi)
                   ? NULL
                   : api_.eglCreateContext(display_, config, NULL, es2);
    if (!context_) {
        fprintf(out_, "TRY blue, GLES: %s %s\n", failed ? failed : "no context", why);
        return;
    }
    const bool bound = api_.eglMakeCurrent(display_, surface_, surface_, context_) != 0;
    outcome(api_, bound, current);
    if (bound) {
        api_.glClearColor(0.0f, 0.0f, 1.0f, 1.0f);
        api_.glClear(kGlColorBufferBit);
        api_.glFinish();
        // What a picture could be drawn with: this stack may have no shader compiler.
        const unsigned char *(*string)(unsigned) = NULL;
        void (*integer)(unsigned, int *) = NULL;
        void *symbols[2] = {dlsym(api_.gles, "glGetString"), dlsym(api_.gles, "glGetIntegerv")};
        memcpy(&string, &symbols[0], sizeof(string));
        memcpy(&integer, &symbols[1], sizeof(integer));
        const unsigned names[] = {kGlRenderer, kGlVersion, kGlExtensions};
        for (size_t i = 0; string && i < 3; ++i) {
            const unsigned char *text = string(names[i]);
            fprintf(out_, "GL %s\n", text ? reinterpret_cast<const char *>(text) : "-");
        }
        int compiler = 0, formats = 0;
        if (integer) {
            integer(kGlShaderCompiler, &compiler);
            integer(kGlBinaryFormats, &formats);
            fprintf(out_, "GL shader compiler %d, binary formats %d\n", compiler, formats);
        }
    }
    outcome(api_, api_.eglSwapBuffers(display_, surface_) != 0, swapped);
    show();
    fprintf(out_, "TRY blue, GLES: current %s, swap %s\n", current, swapped);
    (void)waitUntil(nowMs() + kLookMs);
}

void Probe::tryPosting() {
    const ConfigInfo locked = config_;
    show();
    tryCurrent("yellow, current without a context", NULL, FillYellow);
    ConfigInfo gles = ConfigInfo();
    EGLConfig drawable = configOf(0, true, gles);
    if (drawable && api_.eglBindAPI(kEglOpenGlEsApi)) {
        const EGLint es2[] = {kEglContextClientVersion, 2, kEglNone};
        context_ = api_.eglCreateContext(display_, drawable, NULL, es2);
        if (context_) {
            tryCurrent("cyan, a GLES config's context", context_, FillCyan);
        }
    }
    EGLConfig config = configOf(locked.id, false, config_);
    if (config && !stopAsked()) {
        trySingleBuffer(config);
    }
    if (drawable && !stopAsked()) {
        config_ = gles;
        tryGles(drawable);
    }
}

} // namespace kd
} // namespace display
} // namespace nbt
