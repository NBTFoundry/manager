// SPDX-License-Identifier: MPL-2.0
/* The connection to the EntryNav2's compositor (wayland_link.hpp). */
#ifdef NBT_ENTRYNAV2

#include "wayland_link.hpp"

#include "nbt/log.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

namespace nbt {
namespace display {
namespace wayland {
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

bool connect() {
    shared.display = wl_display_connect(NULL);
    if (!shared.display) {
        (void)failed("no Wayland compositor", errno);
        return false;
    }
    shared.registry = wl_proxy_marshal_constructor(shared.display, kDisplayGetRegistry,
                                                   &wl_registry_interface, NULL);
    if (!shared.registry ||
        wl_proxy_add_listener(shared.registry, reinterpret_cast<void (**)(void)>(&registryEvents),
                              NULL) ||
        wl_display_roundtrip(shared.display) < 0 || !shared.compositor || !shared.shm) {
        disconnect();
        (void)failed("the Wayland compositor lacks wl_compositor or wl_shm", ENOTSUP);
        return false;
    }
    const int refused = ilm_initWithNativedisplay(shared.display);
    if (refused) {
        nbt_logf("display: LayerManager's client refused: %d", refused);
        disconnect();
        errno = EIO;
        return false;
    }
    return true;
}

} // namespace

struct _screen_context *retain() {
    if (!shared.users && !connect()) {
        return NULL;
    }
    ++shared.users;
    return &shared;
}

void release() {
    if (shared.users > 0 && !--shared.users) {
        (void)ilm_destroy();
        disconnect();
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

void watchRelease(struct _screen_buffer *buffer) {
    (void)wl_proxy_add_listener(buffer->proxy, reinterpret_cast<void (**)(void)>(&bufferEvents),
                                buffer);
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

} // namespace wayland
} // namespace display
} // namespace nbt

#endif /* NBT_ENTRYNAV2 */
