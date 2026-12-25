// SPDX-License-Identifier: MPL-2.0
/* What the display probe shows (kd_probe_api.hpp) when the lockable surface the menu draws on
 * cannot be posted: a plain picture through GLES, and what could draw more with it. An NBT with
 * software NBT_L15184A (Manager #21) has one lockable config, which no client API can render
 * to. 0.55.4 tried other ways to post a frame on it and made the window visible before one was
 * accepted: the GPU faulted, the display driver crashed and the unit restarted. So such a
 * config never gets a window, and no window is shown before the driver took a frame. */
#include "kd_probe_api.hpp"

#include <dlfcn.h>
#include <string.h>

namespace nbt {
namespace display {
namespace kd {
namespace {

const unsigned kLookMs = 1500;
const unsigned kGlRenderer = 0x1F01, kGlVersion = 0x1F02, kGlExtensions = 0x1F03,
               kGlBinaryFormats = 0x8DF9, kGlShaderCompiler = 0x8DFA;

/* What a picture could be drawn with: this stack may have no shader compiler. */
void describeGl(const Api &api, FILE *out) {
    const unsigned char *(*string)(unsigned) = NULL;
    void (*integer)(unsigned, int *) = NULL;
    void *symbols[2] = {dlsym(api.gles, "glGetString"), dlsym(api.gles, "glGetIntegerv")};
    memcpy(&string, &symbols[0], sizeof(string));
    memcpy(&integer, &symbols[1], sizeof(integer));
    const unsigned names[] = {kGlRenderer, kGlVersion, kGlExtensions};
    for (size_t i = 0; string && i < 3; ++i) {
        const unsigned char *text = string(names[i]);
        fprintf(out, "GL %s\n", text ? reinterpret_cast<const char *>(text) : "-");
    }
    if (integer) {
        int compiler = 0, formats = 0;
        integer(kGlShaderCompiler, &compiler);
        integer(kGlBinaryFormats, &formats);
        fprintf(out, "GL shader compiler %d, binary formats %d\n", compiler, formats);
    }
}

} // namespace

/* The plainest window config GLES 2 renders to: no depth, no alpha. */
EGLConfig Probe::glesConfig(ConfigInfo &info) {
    EGLConfig configs[64];
    EGLint count = 0;
    if (!api_.eglGetConfigs(display_, configs, 64, &count)) {
        return NULL;
    }
    EGLConfig found = NULL;
    for (EGLint i = 0; i < count && i < 64; ++i) {
        ConfigInfo c;
        if (config_info(api_, display_, configs[i], c) && c.window() && c.es2() &&
            (!found || c.depth + c.alpha < info.depth + info.alpha)) {
            found = configs[i];
            info = c;
        }
    }
    return found;
}

void Probe::tryGles() {
    closeWindow();
    ConfigInfo info = ConfigInfo();
    EGLConfig config = glesConfig(info);
    if (!config || stopAsked()) {
        fprintf(out_, "TRY GLES: %s\n", config ? "stopped" : "no config");
        return;
    }
    config_ = info;
    char why[160] = "";
    const char *failed = open(config, NULL, why, sizeof(why));
    const EGLint es2[] = {kEglContextClientVersion, 2, kEglNone};
    context_ = failed || !api_.eglBindAPI(kEglOpenGlEsApi)
                   ? NULL
                   : api_.eglCreateContext(display_, config, NULL, es2);
    if (!context_ || !api_.eglMakeCurrent(display_, surface_, surface_, context_)) {
        fprintf(out_, "TRY GLES: %s %s (EGL error 0x%x)\n", failed ? failed : "context", why,
                static_cast<unsigned>(api_.eglGetError()));
        return;
    }
    describeGl(api_, out_);
    static const struct {
        const char *name;
        float red, green, blue;
    } kColours[] = {{"red", 1.0f, 0.0f, 0.0f}, {"blue", 0.0f, 0.0f, 1.0f}};
    for (size_t i = 0; i < sizeof(kColours) / sizeof(kColours[0]) && !stopAsked(); ++i) {
        fprintf(out_, "TRY GLES %s\n", kColours[i].name); // out before a call that may not return
        api_.glClearColor(kColours[i].red, kColours[i].green, kColours[i].blue, 1.0f);
        api_.glClear(kGlColorBufferBit);
        api_.glFinish();
        if (!api_.eglSwapBuffers(display_, surface_)) {
            fprintf(out_, "TRY GLES %s: swap (EGL error 0x%x)\n", kColours[i].name,
                    static_cast<unsigned>(api_.eglGetError()));
            return;
        }
        if (!shown_) {
            show(); // only now: a frame was accepted
        }
        fprintf(out_, "TRY GLES %s: swap ok\n", kColours[i].name);
        (void)waitUntil(nowMs() + kLookMs);
    }
}

} // namespace kd
} // namespace display
} // namespace nbt
