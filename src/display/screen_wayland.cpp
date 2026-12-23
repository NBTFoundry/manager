// SPDX-License-Identifier: MPL-2.0
/* The EntryNav2's windows (docs/entrynav2.md): the calls of nbt/qnx_screen.h, which
 * ScreenWindow draws through, on the unit's Wayland compositor. A window is a wl_surface with
 * buffers in shared memory; LayerManager knows it by the number in its id string, as on NBT EVO,
 * and only then is it shown (display::Placement). Called from the GUI's thread only. */
#ifdef NBT_ENTRYNAV2

#include "nbt/core/system.hpp"
#include "nbt/log.h"
#include "nbt/qnx_screen.h"

#include <errno.h>
#include <fcntl.h>
#include <new>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

extern "C" {
// The unit's libwayland-client: its public interface, no header of it needed.
struct wl_interface;
extern const struct wl_interface wl_registry_interface, wl_compositor_interface,
    wl_surface_interface, wl_shm_interface, wl_shm_pool_interface, wl_buffer_interface;
struct wl_proxy *wl_proxy_marshal_constructor(struct wl_proxy *proxy, uint32_t opcode,
                                              const struct wl_interface *interface, ...);
void wl_proxy_marshal(struct wl_proxy *proxy, uint32_t opcode, ...);
int wl_proxy_add_listener(struct wl_proxy *proxy, void (**listener)(void), void *data);
void wl_proxy_destroy(struct wl_proxy *proxy);
struct wl_proxy *wl_display_connect(const char *name);
void wl_display_disconnect(struct wl_proxy *display);
int wl_display_get_fd(struct wl_proxy *display);
int wl_display_get_error(struct wl_proxy *display);
int wl_display_roundtrip(struct wl_proxy *display);
int wl_display_flush(struct wl_proxy *display);
int wl_display_dispatch_pending(struct wl_proxy *display);
int wl_display_prepare_read(struct wl_proxy *display);
int wl_display_read_events(struct wl_proxy *display);
void wl_display_cancel_read(struct wl_proxy *display);
// GENIVI's LayerManager client.
int ilm_initWithNativedisplay(struct wl_proxy *display);
int ilm_destroy(void);
int ilm_surfaceCreate(struct wl_proxy *native, int width, int height, int format, unsigned *id);
int ilm_surfaceRemove(unsigned id);
int ilm_commitChanges(void);
}

namespace {

enum { // requests, by their place in the protocol
    kDisplayGetRegistry = 1,
    kRegistryBind = 0,
    kCompositorCreateSurface = 0,
    kShmCreatePool = 0,
    kPoolCreateBuffer = 0,
    kPoolDestroy = 1,
    kBufferDestroy = 0,
    kSurfaceDestroy = 0,
    kSurfaceAttach = 1,
    kSurfaceDamage = 2,
    kSurfaceCommit = 6
};
enum { kShmArgb8888 = 0, kShmXrgb8888 = 1 };
const uint64_t kReleaseMs = 100; // how long a frame waits for the compositor to return a buffer

} // namespace

struct _screen_context { // one connection for all windows: LayerManager's client is the process's
    struct wl_proxy *display, *registry, *compositor, *shm;
    int users;
};

struct _screen_buffer {
    struct wl_proxy *proxy;
    void *pixels;
    int width, height;
    bool busy;     // the compositor may read it
    unsigned sent; // the count of posts at its last
};

struct _screen_window {
    struct wl_proxy *surface;
    struct _screen_buffer buffers[2];
    int count, width, height, format;
    unsigned id;
    bool registered; // LayerManager knows it
    void *memory;
    size_t bytes;
    unsigned posts;
};

namespace {

struct _screen_context shared;

void onGlobal(void *, struct wl_proxy *registry, uint32_t name, const char *interface, uint32_t) {
    const struct wl_interface *wanted = NULL;
    struct wl_proxy **slot = NULL;
    if (!strcmp(interface, "wl_compositor")) {
        wanted = &wl_compositor_interface;
        slot = &shared.compositor;
    } else if (!strcmp(interface, "wl_shm")) {
        wanted = &wl_shm_interface;
        slot = &shared.shm;
    }
    if (slot && !*slot) {
        *slot = wl_proxy_marshal_constructor(registry, kRegistryBind, wanted, name, interface, 1u,
                                             NULL);
    }
}
void onGlobalRemove(void *, struct wl_proxy *, uint32_t) {
}
void onRelease(void *data, struct wl_proxy *) {
    static_cast<struct _screen_buffer *>(data)->busy = false;
}

template <typename First, typename Second> struct Listener {
    First first;
    Second second;
};
Listener<void (*)(void *, struct wl_proxy *, uint32_t, const char *, uint32_t),
         void (*)(void *, struct wl_proxy *, uint32_t)>
    registryEvents = {onGlobal, onGlobalRemove};
Listener<void (*)(void *, struct wl_proxy *), void *> bufferEvents = {onRelease, NULL};

void drop(struct wl_proxy **proxy) {
    if (*proxy) {
        wl_proxy_destroy(*proxy);
        *proxy = NULL;
    }
}

void disconnect() {
    drop(&shared.shm);
    drop(&shared.compositor);
    drop(&shared.registry);
    if (shared.display) {
        wl_display_disconnect(shared.display);
        shared.display = NULL;
    }
}

int failed(const char *what, int error) {
    nbt_logf("display: %s (errno %d)", what, error);
    errno = error ? error : EIO;
    return -1;
}

bool alive() {
    const int error = shared.display ? wl_display_get_error(shared.display) : EPIPE;
    if (error) {
        errno = error;
    }
    return !error;
}

/* Takes what the compositor has sent, waiting up to `ms` for something. LayerManager's client
 * reads the same connection in a thread of its own: only a prepared read may take from it. */
void takeEvents(int ms) {
    while (wl_display_prepare_read(shared.display)) {
        if (wl_display_dispatch_pending(shared.display) < 0) {
            return;
        }
    }
    (void)wl_display_flush(shared.display);
    struct pollfd ready = {wl_display_get_fd(shared.display), POLLIN, 0};
    if (poll(&ready, 1, ms) > 0) {
        (void)wl_display_read_events(shared.display);
    } else {
        wl_display_cancel_read(shared.display);
    }
    (void)wl_display_dispatch_pending(shared.display);
}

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

int sharedMemory(size_t bytes) {
    char path[] = "/dev/shm/nbt-window-XXXXXX";
    const int fd = mkstemp(path);
    if (fd < 0) {
        return -1;
    }
    (void)unlink(path);
    if (fcntl(fd, F_SETFD, FD_CLOEXEC) || ftruncate(fd, static_cast<off_t>(bytes))) {
        const int error = errno;
        close(fd);
        errno = error;
        return -1;
    }
    return fd;
}

} // namespace

extern "C" {

int screen_create_context(nbt_screen_context *context, int) {
    if (!shared.users) {
        shared.display = wl_display_connect(NULL);
        if (!shared.display) {
            return failed("no Wayland compositor", errno);
        }
        shared.registry = wl_proxy_marshal_constructor(shared.display, kDisplayGetRegistry,
                                                       &wl_registry_interface, NULL);
        if (!shared.registry ||
            wl_proxy_add_listener(shared.registry,
                                  reinterpret_cast<void (**)(void)>(&registryEvents), NULL) ||
            wl_display_roundtrip(shared.display) < 0 || !shared.compositor || !shared.shm) {
            disconnect();
            return failed("the Wayland compositor lacks wl_compositor or wl_shm", ENOTSUP);
        }
        const int refused = ilm_initWithNativedisplay(shared.display);
        if (refused) {
            nbt_logf("display: LayerManager's client refused: %d", refused);
            disconnect();
            errno = EIO;
            return -1;
        }
    }
    ++shared.users;
    *context = &shared;
    return 0;
}

int screen_destroy_context(nbt_screen_context context) {
    if (context == &shared && shared.users > 0 && !--shared.users) {
        (void)ilm_destroy();
        disconnect();
    }
    return 0;
}

int screen_create_window(nbt_screen_window *window, nbt_screen_context) {
    nbt_screen_window made = new (std::nothrow) _screen_window();
    if (!made) {
        errno = ENOMEM;
        return -1;
    }
    made->surface = wl_proxy_marshal_constructor(shared.compositor, kCompositorCreateSurface,
                                                 &wl_surface_interface, NULL);
    if (!made->surface) {
        delete made;
        return failed("no Wayland surface", errno);
    }
    *window = made;
    return 0;
}

int screen_destroy_window(nbt_screen_window window) {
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
    (void)wl_display_flush(shared.display);
    if (window->memory) {
        (void)munmap(window->memory, window->bytes);
    }
    delete window;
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
        wl_proxy_marshal_constructor(shared.shm, kShmCreatePool, &wl_shm_pool_interface, NULL, fd,
                                     static_cast<int>(window->bytes));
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
        (void)wl_proxy_add_listener(buffer.proxy, reinterpret_cast<void (**)(void)>(&bufferEvents),
                                    &buffer);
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
