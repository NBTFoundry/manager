// SPDX-License-Identifier: MPL-2.0
/* The EntryNav2's windows (docs/entrynav2.md): the calls of nbt/qnx_screen.h, which
 * ScreenWindow draws through, on the unit's Wayland compositor. A window is a wl_surface with
 * buffers in shared memory; LayerManager knows it by the number in its id string, as on NBT EVO,
 * and only then is it shown (display::Placement). Called from the GUI's thread only. */
#ifdef NBT_ENTRYNAV2

#include "wayland_link.hpp"

#include "nbt/core/system.hpp"
#include "nbt/log.h"

#include <errno.h>
#include <memory>
#include <new>
#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>

using namespace nbt::display::wayland;

namespace {

const uint64_t kReleaseMs = 100; // how long a frame waits for the compositor to return a buffer

struct _screen_buffer *freeBuffer(nbt_screen_window window) {
    struct _screen_buffer *found = NULL;
    for (int i = 0; i < window->count; ++i) {
        struct _screen_buffer &buffer = window->buffers[i];
        if (!buffer.busy && (!found || buffer.sent < found->sent)) {
            found = &buffer;
        }
    }
    return found;
}

} // namespace

extern "C" {

int screen_create_context(nbt_screen_context *context, int) {
    *context = retain();
    return *context ? 0 : -1;
}

int screen_destroy_context(nbt_screen_context context) {
    if (context) {
        release();
    }
    return 0;
}

int screen_create_window(nbt_screen_window *window, nbt_screen_context context) {
    std::unique_ptr<_screen_window> made(new (std::nothrow) _screen_window());
    if (!made) {
        errno = ENOMEM;
        return -1;
    }
    made->surface = wl_proxy_marshal_constructor(context->compositor, kCompositorCreateSurface,
                                                 &wl_surface_interface, NULL);
    if (!made->surface) {
        return failed("no Wayland surface", errno);
    }
    made->context = context;
    *window = made.release();
    return 0;
}

int screen_destroy_window(nbt_screen_window window) {
    const std::unique_ptr<_screen_window> owned(window);
    if (window->registered) {
        (void)ilm_surfaceRemove(window->id);
        (void)ilm_commitChanges();
    }
    wl_proxy_marshal(window->surface, kSurfaceDestroy);
    wl_proxy_destroy(window->surface);
    for (int i = 0; i < window->count; ++i) {
        wl_proxy_marshal(window->buffers[i].proxy, kBufferDestroy);
        wl_proxy_destroy(window->buffers[i].proxy);
    }
    (void)wl_display_flush(window->context->display);
    if (window->memory) {
        (void)munmap(window->memory, window->bytes);
    }
    return 0;
}

int screen_set_window_property_iv(nbt_screen_window window, int property, const int *value) {
    if (property == NBT_SCREEN_PROPERTY_BUFFER_SIZE) {
        window->width = value[0];
        window->height = value[1];
    } else if (property == NBT_SCREEN_PROPERTY_FORMAT) {
        window->format = value[0] == NBT_SCREEN_FORMAT_RGBA8888 ? kShmArgb8888 : kShmXrgb8888;
    }
    return 0; // the rest is LayerManager's here
}

int screen_set_window_property_cv(nbt_screen_window window, int property, int, const char *value) {
    if (property == NBT_SCREEN_PROPERTY_ID_STRING) {
        window->id = static_cast<unsigned>(strtoul(value, NULL, 10));
    }
    return 0;
}

int screen_create_window_buffers(nbt_screen_window window, int count) {
    if (window->count || count < 1 || count > 2 || window->width <= 0 || window->height <= 0) {
        errno = EINVAL;
        return -1;
    }
    const int stride = window->width * 4;
    const size_t each = static_cast<size_t>(stride) * static_cast<size_t>(window->height);
    window->bytes = each * static_cast<size_t>(count);
    const int fd = sharedMemory(window->bytes);
    void *memory =
        fd < 0 ? MAP_FAILED : mmap(NULL, window->bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (memory == MAP_FAILED) {
        const int error = errno;
        if (fd >= 0) {
            close(fd);
        }
        return failed("no shared memory for the window", error);
    }
    window->memory = memory;
    struct wl_proxy *pool =
        wl_proxy_marshal_constructor(window->context->shm, kShmCreatePool, &wl_shm_pool_interface,
                                     NULL, fd, static_cast<int>(window->bytes));
    close(fd);
    for (int i = 0; pool && i < count; ++i) {
        struct _screen_buffer &buffer = window->buffers[i];
        const size_t offset = each * static_cast<size_t>(i);
        buffer.proxy = wl_proxy_marshal_constructor(
            pool, kPoolCreateBuffer, &wl_buffer_interface, NULL, static_cast<int>(offset),
            window->width, window->height, stride, static_cast<uint32_t>(window->format));
        if (!buffer.proxy) {
            break;
        }
        buffer.pixels = static_cast<char *>(memory) + offset;
        buffer.width = window->width;
        buffer.height = window->height;
        window->count = i + 1;
        watchRelease(&buffer);
    }
    if (pool) {
        wl_proxy_marshal(pool, kPoolDestroy);
        wl_proxy_destroy(pool);
    }
    if (window->count != count) {
        return failed("no Wayland buffer", errno);
    }
    if (window->id) {
        const int refused =
            ilm_surfaceCreate(window->surface, window->width, window->height, 0, &window->id);
        if (refused) {
            nbt_logf("display: LayerManager refused surface %u: %d", window->id, refused);
            errno = EIO;
            return -1;
        }
        window->registered = true;
        (void)ilm_commitChanges();
    }
    return alive() ? 0 : -1;
}

/* NBT_SCREEN_PROPERTY_RENDER_BUFFERS: the one to draw into first. */
int screen_get_window_property_pv(nbt_screen_window window, int property, void **value) {
    if (property != NBT_SCREEN_PROPERTY_RENDER_BUFFERS || !window->count) {
        errno = EINVAL;
        return -1;
    }
    takeEvents(0);
    struct _screen_buffer *next = freeBuffer(window);
    const nbt::core::Result<uint64_t> start = nbt::core::monotonicMs();
    while (!next && start.ok() && alive()) {
        const nbt::core::Result<uint64_t> now = nbt::core::monotonicMs();
        if (!now.ok() || now.value() - start.value() >= kReleaseMs) {
            break;
        }
        takeEvents(static_cast<int>(kReleaseMs - (now.value() - start.value())));
        next = freeBuffer(window);
    }
    if (!alive()) {
        return -1;
    }
    if (!next) { // both still with the compositor: the older one, at worst a torn frame
        next = window->count == 2 && window->buffers[1].sent < window->buffers[0].sent
                   ? &window->buffers[1]
                   : &window->buffers[0];
    }
    value[0] = next;
    if (window->count == 2) {
        value[1] = next == &window->buffers[0] ? &window->buffers[1] : &window->buffers[0];
    }
    return 0;
}

int screen_get_buffer_property_pv(nbt_screen_buffer buffer, int property, void **value) {
    if (property != NBT_SCREEN_PROPERTY_POINTER) {
        errno = EINVAL;
        return -1;
    }
    *value = buffer->pixels;
    return 0;
}

int screen_get_buffer_property_iv(nbt_screen_buffer buffer, int property, int *value) {
    if (property != NBT_SCREEN_PROPERTY_STRIDE && property != NBT_SCREEN_PROPERTY_SIZE) {
        errno = EINVAL;
        return -1;
    }
    *value = property == NBT_SCREEN_PROPERTY_STRIDE ? buffer->width * 4
                                                    : buffer->width * 4 * buffer->height;
    return 0;
}

int screen_post_window(nbt_screen_window window, nbt_screen_buffer buffer, int count,
                       const int *rectangles, int) {
    wl_proxy_marshal(window->surface, kSurfaceAttach, buffer->proxy, 0, 0);
    for (int i = 0; i < count; ++i) {
        const int *area = rectangles + i * 4;
        wl_proxy_marshal(window->surface, kSurfaceDamage, area[0], area[1], area[2], area[3]);
    }
    wl_proxy_marshal(window->surface, kSurfaceCommit);
    buffer->busy = true;
    buffer->sent = ++window->posts;
    takeEvents(0);
    return alive() ? 0 : -1;
}

} // extern "C"

#endif /* NBT_ENTRYNAV2 */
