// SPDX-License-Identifier: MPL-2.0
#include "nbt/kombi/screen.hpp"
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

extern "C" {
int screen_get_display_property_iv(void *, int, int *);
int screen_get_context_property_iv(nbt_screen_context, int, int *);
int screen_get_context_property_pv(nbt_screen_context, int, void **);
int screen_get_window_property_iv(nbt_screen_window, int, int *);
int screen_set_window_property_pv(nbt_screen_window, int, void **);
int screen_flush_context(nbt_screen_context, int);
}

namespace nbt {
namespace kombi {
namespace {
// Extra Screen 6.5 properties for an explicitly selected secondary display.
enum {
    Output = 11,
    Opacity = 16,
    Position = 35,
    Source = 42,
    Transparency = 46,
    BufferCount = 53,
    Order = 54,
    Count = 59,
    Outputs = 60
};
const int extent[] = {800, 480};
const int origin[] = {0, 0};
bool same(const int *size) {
    return size[0] == extent[0] && size[1] == extent[1];
}

#ifdef __QNX__
// A context with the window manager flag can adopt an unmanaged display.
// Require a single existing manager record per display before opening it.
bool managed(const char *server, unsigned index) {
    char path[320];
    const int n = snprintf(path, sizeof(path), "/dev/screen/%s/dpy-%u", server, index);
    if (n < 0 || size_t(n) >= sizeof(path)) {
        return false;
    }
    FILE *f = fopen(path, "r");
    if (!f) {
        return false;
    }
    char line[256];
    bool found = false;
    for (unsigned i = 0; i < 256 && fgets(line, sizeof(line), f); ++i) {
        const char prefix[] = "window manager = ";
        if (!strncmp(line, prefix, sizeof(prefix) - 1)) {
            const char *id = line + sizeof(prefix) - 1;
            const size_t digits = strspn(id, "0123456789");
            found = digits && digits <= 10 && *id != '0' && !strcmp(id + digits, "\n");
            break;
        }
    }
    return !fclose(f) && found;
}
bool existingManagers() {
    DIR *d = opendir("/dev/screen");
    if (!d) {
        return false;
    }
    unsigned servers = 0;
    for (unsigned n = 0;; ++n) {
        errno = 0;
        const dirent *entry = readdir(d);
        if (!entry || n == 256) {
            if (entry || errno) {
                servers = 0;
            }
            break;
        }
        const char *name = entry->d_name;
        if (name[0] != '.' && managed(name, 1) && managed(name, 2)) {
            ++servers;
        }
    }
    return !closedir(d) && servers == 1;
}
#endif
} // namespace

bool Screen::set(int property, int value) {
    return !screen_set_window_property_iv(window_, property, &value);
}
bool Screen::verify() const {
    int value[2] = {};
    void *owner = nullptr;
    if (!display_ || !window_ || screen_get_window_property_pv(window_, Output, &owner) ||
        owner != display_ ||
        screen_get_display_property_iv(owner, NBT_SCREEN_PROPERTY_SIZE, value) || !same(value)) {
        return false;
    }
    const int pairs[] = {NBT_SCREEN_PROPERTY_SIZE, Source, NBT_SCREEN_PROPERTY_BUFFER_SIZE};
    for (int property : pairs) {
        if (screen_get_window_property_iv(window_, property, value) || !same(value)) {
            return false;
        }
    }
    const int keys[][2] = {{NBT_SCREEN_PROPERTY_VISIBLE, visible_},
                           {Opacity, 255},
                           {Transparency, 0},
                           {NBT_SCREEN_PROPERTY_FORMAT, NBT_SCREEN_FORMAT_RGBA8888}};
    for (const auto &key : keys) {
        if (screen_get_window_property_iv(window_, key[0], value) || *value != key[1]) {
            return false;
        }
    }
    return !screen_get_window_property_iv(window_, Position, value) && !value[0] && !value[1] &&
           (!visible_ || (!screen_get_window_property_iv(window_, Order, value) && *value == 1000));
}
bool Screen::configure() {
    int n = 0;
    void *outputs[2] = {};
    if (screen_create_context(&context_, 1) || !context_ ||
        screen_get_context_property_iv(context_, Count, &n) || n != 2 ||
        screen_get_context_property_pv(context_, Outputs, outputs) || !outputs[0] || !outputs[1] ||
        outputs[0] == outputs[1]) {
        return false;
    }
    display_ = outputs[1];
    // Our scene-1 surface 9000. Never attach to the navigation window.
    const char name[] = "268444456";
    if (screen_create_window(&window_, context_) || !window_ ||
        !set(NBT_SCREEN_PROPERTY_VISIBLE, 0) ||
        screen_set_window_property_pv(window_, Output, &display_) ||
        screen_set_window_property_cv(window_, NBT_SCREEN_PROPERTY_ID_STRING, sizeof(name) - 1,
                                      name) ||
        !set(NBT_SCREEN_PROPERTY_FORMAT, NBT_SCREEN_FORMAT_RGBA8888) ||
        !set(NBT_SCREEN_PROPERTY_USAGE, 6) || !set(Transparency, 0) || !set(Opacity, 255) ||
        screen_set_window_property_iv(window_, Position, origin)) {
        return false;
    }
    const int geometry[] = {NBT_SCREEN_PROPERTY_BUFFER_SIZE, Source, NBT_SCREEN_PROPERTY_SIZE};
    for (int key : geometry) {
        if (screen_set_window_property_iv(window_, key, extent)) {
            return false;
        }
    }
    return !screen_create_window_buffers(window_, 2) && verify();
}
bool Screen::create() {
    if (context_ || window_ || !state_.permits(false)) {
        return false;
    }
#ifdef __QNX__
    if (!existingManagers()) {
        return false;
    }
#endif
    if (configure()) {
        return true;
    }
    destroy();
    return false;
}
bool Screen::show(uint8_t target, const uint8_t *pixels, size_t size) {
    int n = 0;
    void *buffers[2] = {};
    if (!state_.permits(false) || !verify() ||
        screen_get_window_property_iv(window_, BufferCount, &n) || n < 1 || n > 2 ||
        screen_get_window_property_pv(window_, NBT_SCREEN_PROPERTY_RENDER_BUFFERS, buffers) ||
        !buffers[0]) {
        return false;
    }
    const auto back = static_cast<nbt_screen_buffer>(buffers[0]);
    void *memory = nullptr;
    int dims[2] = {}, format = 0, pitch = 0;
    if (screen_get_buffer_property_iv(back, NBT_SCREEN_PROPERTY_BUFFER_SIZE, dims) || !same(dims) ||
        screen_get_buffer_property_iv(back, NBT_SCREEN_PROPERTY_FORMAT, &format) ||
        format != NBT_SCREEN_FORMAT_RGBA8888 ||
        screen_get_buffer_property_iv(back, NBT_SCREEN_PROPERTY_STRIDE, &pitch) || pitch < 3200 ||
        pitch > 16384 ||
        screen_get_buffer_property_pv(back, NBT_SCREEN_PROPERTY_POINTER, &memory)) {
        return false;
    }
    const int rect[] = {0, 0, 800, 480};
    if (!compose(target, ++counter_, pixels, size, static_cast<uint8_t *>(memory), size_t(pitch),
                 size_t(pitch) * 480) ||
        !state_.permits(false) || screen_post_window(window_, back, 1, rect, 0)) {
        return false;
    }
    if (!visible_) {
        // Allow the scene manager to register the window before raising it.
        usleep(200000);
        if (!state_.permits(false) || !verify() || !set(Order, 1000) ||
            !set(NBT_SCREEN_PROPERTY_VISIBLE, 1) || screen_flush_context(context_, 1)) {
            return false;
        }
        visible_ = true;
    }
    return verify();
}
bool Screen::destroy() {
    bool ok = true;
    if (window_) {
        ok = set(NBT_SCREEN_PROPERTY_VISIBLE, 0);
        ok = !screen_destroy_window(window_) && ok;
    }
    if (context_) {
        ok = !screen_destroy_context(context_) && ok;
    }
    visible_ = false;
    context_ = nullptr;
    display_ = nullptr;
    window_ = nullptr;
    return ok;
}
} // namespace kombi
} // namespace nbt
