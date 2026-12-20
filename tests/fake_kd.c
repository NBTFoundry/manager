// SPDX-License-Identifier: MPL-2.0
/* The original NBT's libKD, libEGL and libGLESv2_CM for the display probe's tests
 * (tests/test_display_probe.py builds it as all three): each call logged to NBT_FAKE_KD_LOG,
 * two configs (16-bit lockable, 32-bit not), a lockable surface in the low 4 GiB (its address
 * fits EGL's 32-bit attribute), and what is still alive logged at exit.
 * NBT_FAKE_KD_HANG=swap: eglSwapBuffers never returns. NBT_FAKE_KD_SWAP_NEEDS_CURRENT=1: a swap
 * without the surface current fails. NBT_FAKE_KD_NO_ES2=1: no config GLES 2 renders to.
 * NBT_FAKE_KD_DESKTOP=WxH: the desktop's size. */
#define _GNU_SOURCE
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

typedef int32_t EGLint;
static int initialized, displays, windows, surfaces, contexts, locked, current;
static EGLint lastError = 0x3000;
static char display, desktop, configs[2];
static struct surface {
    int width, height, bytes;
    unsigned char *pixels;
} surface;

static void say(const char *format, ...) {
    const char *path = getenv("NBT_FAKE_KD_LOG");
    FILE *out = path ? fopen(path, "a") : NULL;
    if (!out) {
        return;
    }
    va_list args;
    va_start(args, format);
    vfprintf(out, format, args);
    va_end(args);
    fputc('\n', out);
    fclose(out);
}

static void before(const char *call) {
    if (!initialized) {
        say("ERROR %s before kdInitializeNV", call);
    }
    say("%s", call);
}

__attribute__((destructor)) static void atExit(void) {
    say("live windows=%d surfaces=%d contexts=%d displays=%d locked=%d", windows, surfaces,
        contexts, displays, locked);
}

int kdInitializeNV(void) {
    initialized = 1;
    say("kdInitializeNV");
    return 0;
}
void *kdGetDesktopNV(const char *name, void *user) {
    (void)user;
    before("kdGetDesktopNV");
    say("desktop %s", name);
    return &desktop;
}
int kdGetDesktopPropertyivNV(void *d, int name, int *value) {
    const char *size = getenv("NBT_FAKE_KD_DESKTOP");
    before("kdGetDesktopPropertyivNV");
    if (d != &desktop || name != 0xfc) {
        return -1;
    }
    value[0] = 1280;
    value[1] = 480;
    return size && sscanf(size, "%dx%d", &value[0], &value[1]) != 2 ? -1 : 0;
}
int kdReleaseDesktopNV(void *d) {
    return d == &desktop ? 0 : -1;
}
void *kdCreateWindow(void *dpy, void *config, void *user) {
    (void)user;
    before("kdCreateWindow");
    say("window config %d", config == &configs[0] ? 1 : 2);
    ++windows;
    return dpy == &display ? malloc(1) : NULL;
}
int kdSetWindowPropertyiv(void *window, int name, const int *value) {
    say("kdSetWindowPropertyiv %d %d %d", name, value[0], value[1]);
    surface.width = value[0];
    surface.height = value[1];
    return window ? 0 : -1;
}
int kdSetWindowPropertycv(void *window, int name, const char *value) {
    say("kdSetWindowPropertycv %d %s", name, value);
    return window ? 0 : -1;
}
int kdRealizeWindow(void *window, void **native) {
    say("kdRealizeWindow");
    *native = window;
    return 0;
}
int kdDestroyWindow(void *window) {
    say("kdDestroyWindow");
    free(window);
    --windows;
    return 0;
}

void *eglGetDisplay(void *native) {
    before("eglGetDisplay");
    return native ? NULL : &display;
}
unsigned eglInitialize(void *dpy, EGLint *major, EGLint *minor) {
    *major = 1;
    *minor = 4;
    displays += dpy == &display;
    return dpy == &display;
}
unsigned eglTerminate(void *dpy) {
    say("eglTerminate");
    displays -= dpy == &display;
    return 1;
}
const char *eglQueryString(void *dpy, EGLint name) {
    (void)dpy;
    return name == 0x3053   ? "Fake NVIDIA"
           : name == 0x3054 ? "1.4 fake"
           : name == 0x308D ? "OpenGL_ES"
                            : "EGL_KHR_lock_surface";
}
unsigned eglGetConfigs(void *dpy, void **out, EGLint size, EGLint *n) {
    (void)dpy;
    *n = size < 2 ? size : 2;
    for (EGLint i = 0; i < *n; ++i) {
        out[i] = &configs[i];
    }
    return 1;
}
unsigned eglGetConfigAttrib(void *dpy, void *config, EGLint name, EGLint *value) {
    const int deep = config == &configs[1];
    (void)dpy;
    switch (name) {
    case 0x3028:
        *value = deep ? 2 : 1;
        break;
    case 0x3024:
    case 0x3022:
        *value = deep ? 8 : 5;
        break;
    case 0x3023:
        *value = deep ? 8 : 6;
        break;
    case 0x3021:
        *value = deep ? 8 : 0;
        break;
    case 0x3020:
        *value = deep ? 32 : 16;
        break;
    case 0x3033:
        *value = deep ? 0x4 : 0x84;
        break;
    case 0x3040:
        *value = getenv("NBT_FAKE_KD_NO_ES2") ? 0x1 : 0x4;
        break;
    default:
        *value = 0;
        break;
    }
    return 1;
}
unsigned eglBindAPI(unsigned api) {
    return api == 0x30A0;
}
void *eglCreateContext(void *dpy, void *config, void *share, const EGLint *attributes) {
    (void)config, (void)share;
    say("eglCreateContext version %d", attributes ? attributes[1] : 0);
    ++contexts;
    return dpy == &display ? malloc(1) : NULL;
}
unsigned eglDestroyContext(void *dpy, void *context) {
    (void)dpy;
    say("eglDestroyContext");
    free(context);
    --contexts;
    return 1;
}
void *eglCreateWindowSurface(void *dpy, void *config, void *native, const EGLint *attributes) {
    (void)dpy, (void)attributes;
    say("eglCreateWindowSurface");
    surface.bytes = config == &configs[1] ? 4 : 2;
    surface.pixels = mmap(NULL, (size_t)(surface.width * surface.height * surface.bytes),
                          PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
    ++surfaces;
    return native && surface.pixels != MAP_FAILED ? &surface : NULL;
}
unsigned eglDestroySurface(void *dpy, void *s) {
    (void)dpy;
    say("eglDestroySurface");
    munmap(surface.pixels, (size_t)(surface.width * surface.height * surface.bytes));
    --surfaces;
    return s == &surface;
}
unsigned eglMakeCurrent(void *dpy, void *draw, void *read, void *context) {
    (void)dpy, (void)read;
    current = draw != NULL && context != NULL;
    say("eglMakeCurrent %s", current ? "surface" : "none");
    return 1;
}
unsigned eglSwapBuffers(void *dpy, void *s) {
    const char *hang = getenv("NBT_FAKE_KD_HANG");
    (void)dpy;
    say("eglSwapBuffers current=%d", current);
    if (hang && !strcmp(hang, "swap")) {
        for (;;) {
            pause();
        }
    }
    if (getenv("NBT_FAKE_KD_SWAP_NEEDS_CURRENT") && !current) {
        lastError = 0x300D;
        return 0;
    }
    return s == &surface;
}
unsigned eglQuerySurface(void *dpy, void *s, EGLint name, EGLint *value) {
    const int deep = surface.bytes == 4;
    (void)dpy, (void)s;
    switch (name) {
    case 0x3057:
        *value = surface.width;
        return 1;
    case 0x3056:
        *value = surface.height;
        return 1;
    case 0x30C6:
        *value = locked ? (EGLint)(uintptr_t)surface.pixels : 0;
        return locked;
    case 0x30C7:
        *value = surface.width * surface.bytes;
        return locked;
    case 0x30C9:
        *value = deep ? 0 : 11;
        return locked;
    case 0x30CA:
        *value = deep ? 8 : 5;
        return locked;
    case 0x30CB:
        *value = deep ? 16 : 0;
        return locked;
    default:
        return 0;
    }
}
EGLint eglGetError(void) {
    const EGLint error = lastError;
    lastError = 0x3000;
    return error;
}
static unsigned lockSurface(void *dpy, void *s, const EGLint *attributes) {
    (void)dpy, (void)attributes;
    if (current || surface.bytes != 2) {
        say("ERROR lock %s", current ? "while current" : "of a config without the lock bit");
        return 0;
    }
    ++locked;
    return s == &surface;
}
static unsigned unlockSurface(void *dpy, void *s) {
    unsigned first = 0;
    (void)dpy, (void)s;
    memcpy(&first, surface.pixels, (size_t)surface.bytes);
    say("unlock pixel 0x%x", first);
    --locked;
    return 1;
}
void *eglGetProcAddress(const char *name) {
    return !strcmp(name, "eglLockSurfaceKHR")     ? (void *)lockSurface
           : !strcmp(name, "eglUnlockSurfaceKHR") ? (void *)unlockSurface
                                                  : NULL;
}
void glClearColor(float r, float g, float b, float a) {
    say("glClearColor %.0f %.0f %.0f %.0f", r, g, b, a);
}
void glClear(unsigned mask) {
    say("glClear 0x%x current=%d", mask, current);
}
void glFinish(void) {
}
