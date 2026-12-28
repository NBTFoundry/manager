// SPDX-License-Identifier: MPL-2.0
// Receiver fixture for the real Screen window code. No platform libraries.
#include "nbt/kombi/screen.hpp"
#include <assert.h>
#include <string.h>
struct _screen_context {
    bool live;
};
struct _screen_window {
    bool live;
    int properties[64][2];
    void *attached;
};
struct _screen_buffer {
    uint8_t bytes[800 * 480 * 4];
};
namespace {
_screen_context context;
_screen_window window;
_screen_buffer buffer;
int displays[2];
int width = 800;
int pitch = 3200;
int posted = 0;
} // namespace
namespace kombi_test {
bool (*observe)(const uint8_t *, size_t) = nullptr;
}
extern "C" {
int screen_create_context(nbt_screen_context *out, int flags) {
    assert(flags == 1 && !context.live);
    *out = &context;
    context.live = true;
    return 0;
}
int screen_destroy_context(nbt_screen_context c) {
    assert(c == &context && context.live && !window.live);
    context.live = false;
    return 0;
}
int screen_get_context_property_iv(nbt_screen_context c, int key, int *v) {
    assert(c == &context && key == 59);
    *v = 2;
    return 0;
}
int screen_get_context_property_pv(nbt_screen_context c, int key, void **v) {
    assert(c == &context && key == 60);
    v[0] = &displays[0];
    v[1] = &displays[1];
    return 0;
}
int screen_get_display_property_iv(void *display, int key, int *v) {
    assert(display == &displays[1] && key == 40);
    v[0] = width;
    v[1] = 480;
    return 0;
}
int screen_create_window(nbt_screen_window *w, nbt_screen_context c) {
    assert(c == &context && context.live && !window.live);
    window = _screen_window();
    window.live = true;
    *w = &window;
    return 0;
}
int screen_destroy_window(nbt_screen_window w) {
    assert(w == &window && window.live);
    window.live = false;
    return 0;
}
int screen_set_window_property_iv(nbt_screen_window w, int key, const int *v) {
    assert(w == &window && key >= 0 && key < 64);
    window.properties[key][0] = v[0];
    if (key == 5 || key == 35 || key == 40 || key == 42) {
        window.properties[key][1] = v[1];
    }
    return 0;
}
int screen_get_window_property_iv(nbt_screen_window w, int key, int *v) {
    assert(w == &window && key >= 0 && key < 64);
    v[0] = window.properties[key][0];
    if (key == 5 || key == 35 || key == 40 || key == 42) {
        v[1] = window.properties[key][1];
    }
    return 0;
}
int screen_set_window_property_pv(nbt_screen_window w, int key, void **v) {
    assert(w == &window && key == 11 && *v == &displays[1]);
    w->attached = *v;
    return 0;
}
int screen_set_window_property_cv(nbt_screen_window w, int key, int n, const char *v) {
    assert(w == &window && key == 20 && n == 9 && !memcmp(v, "268444456", 9));
    return 0;
}
int screen_create_window_buffers(nbt_screen_window w, int count) {
    assert(w == &window && count == 2 && !w->properties[51][0]);
    w->properties[53][0] = count;
    return 0;
}
int screen_get_window_property_pv(nbt_screen_window w, int key, void **v) {
    assert(w == &window && (key == 11 || key == 37));
    *v = key == 11 ? w->attached : &buffer;
    return 0;
}
int screen_get_buffer_property_iv(nbt_screen_buffer b, int key, int *v) {
    assert(b == &buffer);
    if (key == 44) {
        *v = pitch;
    } else if (key == 5) {
        v[0] = 800;
        v[1] = 480;
    } else if (key == 14) {
        *v = 8;
    } else {
        return -1;
    }
    return 0;
}
int screen_get_buffer_property_pv(nbt_screen_buffer b, int key, void **v) {
    assert(b == &buffer && key == 34);
    *v = b->bytes;
    return 0;
}
int screen_post_window(nbt_screen_window w, nbt_screen_buffer b, int count, const int *damage,
                       int flags) {
    assert(w == &window && b == &buffer && count == 1 && !flags && damage[2] == 800 &&
           damage[3] == 480);
    ++posted;
    return !kombi_test::observe || kombi_test::observe(b->bytes, sizeof(b->bytes)) ? 0 : -1;
}
int screen_flush_context(nbt_screen_context c, int flags) {
    assert(c == &context && flags == 1);
    return 0;
}
}
void screenTests() {
    using namespace nbt::kombi;
    struct GuardFixture final : Guard {
        Vehicle read() override {
            return Vehicle::Parked;
        }
    } parked;
    Screen output(parked);
    width = 799;
    assert(!output.create() && !context.live);
    width = 800;
    assert(output.create() && window.live);
    pitch = 3199;
    assert(!output.show(1, nullptr, 0) && !posted);
    pitch = 3200;
    assert(output.show(1, nullptr, 0) && posted == 1 && window.properties[51][0]);
    window.attached = &displays[0];
    assert(!output.show(1, nullptr, 0) && posted == 1);
    assert(output.destroy() && !window.live && !context.live);
}
