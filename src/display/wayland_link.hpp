// SPDX-License-Identifier: MPL-2.0
/* The EntryNav2's compositor, as screen_wayland.cpp's windows use it: the one connection of the
 * process, its events and shared memory. */
#ifndef NBT_DISPLAY_WAYLAND_LINK_HPP
#define NBT_DISPLAY_WAYLAND_LINK_HPP

#include "nbt/qnx_screen.h"

#include <stddef.h>
#include <stdint.h>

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

namespace nbt {
namespace display {
namespace wayland {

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

} // namespace wayland
} // namespace display
} // namespace nbt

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
    struct _screen_context *context;
    struct wl_proxy *surface;
    struct _screen_buffer buffers[2];
    int count, width, height, format;
    unsigned id;
    bool registered; // LayerManager knows it
    void *memory;
    size_t bytes;
    unsigned posts;
};

namespace nbt {
namespace display {
namespace wayland {

/* The connection; NULL (logged, errno) without a compositor or LayerManager. */
struct _screen_context *retain();
void release();

/* Logs `what`, sets errno (EIO for none) and gives -1. */
int failed(const char *what, int error);
/* Whether the connection stands; errno says why not. */
bool alive();
/* Takes what the compositor has sent, waiting up to `ms` for something. */
void takeEvents(int ms);
/* The buffer's `busy` follows the compositor's release from now on. */
void watchRelease(struct _screen_buffer *buffer);
/* A shared memory file of `bytes`, without a name; -1 with errno. */
int sharedMemory(size_t bytes);

} // namespace wayland
} // namespace display
} // namespace nbt

#endif /* NBT_DISPLAY_WAYLAND_LINK_HPP */
