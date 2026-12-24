// SPDX-License-Identifier: MPL-2.0
/* The display probe's EGL lines and test frames (kd_probe_api.hpp), on the SDK's libraries,
 * configs and locked bitmaps (nbt/app/video_kd.hpp). */
#include "kd_probe_api.hpp"

#include <stdio.h>
#include <string.h>

namespace nbt {
namespace display {
namespace kd {
namespace {

const unsigned kConfigsMax = 64;

} // namespace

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
        if (!config_info(api, display, configs[i], c)) {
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

bool drawLocked(const Api &api, EGLDisplay display, EGLSurface surface, const ConfigInfo &config,
                int width, int height, long frame, char *why, size_t size) {
    Bitmap bitmap;
    if (!lock(api, display, surface, config, width, height, &bitmap, why, size)) {
        return false;
    }
    // One row, then copied to every row: what the manager's frame copy costs.
    unsigned char row[4096 * 4];
    const size_t bytes = static_cast<size_t>(bitmap.bytes);
    for (int x = 0; x < width; ++x) {
        const unsigned v = static_cast<unsigned>((x * 255 / width + frame * 8) & 255);
        const uint32_t pixel = frame < 0
                                   ? pack(bitmap, frame == FillRed || frame == FillYellow ? 255 : 0,
                                          frame == FillRed ? 0 : 255, frame == FillCyan ? 255 : 0)
                                   : pack(bitmap, v, 255 - v, 96);
        const uint16_t half = static_cast<uint16_t>(pixel);
        memcpy(row + static_cast<size_t>(x) * bytes,
               bytes == 4 ? static_cast<const void *>(&pixel) : &half, bytes);
    }
    for (int y = 0; y < height; ++y) {
        memcpy(bitmap.pixels + static_cast<size_t>(y) * static_cast<size_t>(bitmap.pitch), row,
               static_cast<size_t>(width) * bytes);
    }
    return unlock(api, display, surface, why, size);
}

} // namespace kd
} // namespace display
} // namespace nbt
