// SPDX-License-Identifier: MPL-2.0
// iDrive's accessory driver (devc-serusb-aoap) and capability `accessory`: it
// keeps a read queued on the accessory's bulk-in endpoint and hands transfers
// to whichever client reads next, so it must not run while an application
// holds the phone. Its path is claimed, every open of it refused, so iDrive's
// media launcher cannot start it (it then leaves that accessory alone); QNX
// drops the claim when the host process ends. Where the claim does not take,
// running drivers are stopped instead.
#include "nbt/usb/accessory_port.hpp"

#if defined(__QNX__) || defined(NBT_USB_FAKE)
#include "accessory_internal.hpp"

#include "nbt/log.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifdef __QNX__
#include <devctl.h>
#include <sys/dispatch.h>
#include <sys/iofunc.h>
#include <sys/procfs.h>
#endif

namespace nbt {
namespace usb {

namespace {

const char kDriver[] = "devc-serusb-aoap";
// Where the media launcher starts it from (umass-enum.cfg), and what /opt/mm
// resolves to on the car.
const char *const kDriverPaths[] = {"/opt/mm/bin/devc-serusb-aoap",
                                    "/fs/sda0/opt/mm/bin/devc-serusb-aoap"};
const unsigned kPaths = sizeof(kDriverPaths) / sizeof(kDriverPaths[0]);
const uint64_t kKillAfterMs = 2000; // it ignores SIGTERM while it holds a phone

} // namespace

#ifdef __QNX__

struct AccessoryPort::Claim {
    dispatch_t *dispatch;
    dispatch_context_t *context;
    int ids[kPaths];
    iofunc_attr_t attr;
    resmgr_connect_funcs_t connect;
    resmgr_io_funcs_t io;
    pthread_t thread;
    bool threaded;
    volatile bool running;
};

namespace {

int refuse(resmgr_context_t *, io_open_t *, RESMGR_HANDLE_T *, void *) {
    return EACCES;
}

void *serve(void *self) {
    AccessoryPort::Claim &c = *static_cast<AccessoryPort::Claim *>(self);
    struct timespec tick = {0, 500000000L}; // running is checked twice a second
    dispatch_timeout(c.dispatch, &tick);
    while (c.running) {
        dispatch_context_t *ready = dispatch_block(c.context);
        if (ready) {
            c.context = ready;
            dispatch_handler(ready);
        } else if (errno != ETIMEDOUT && errno != EINTR) {
            break;
        }
    }
    return NULL;
}

void freeClaim(AccessoryPort::Claim *c) {
    for (unsigned i = 0; i < kPaths; ++i) {
        if (c->ids[i] != -1) {
            resmgr_detach(c->dispatch, c->ids[i], _RESMGR_DETACH_ALL);
        }
    }
    if (c->threaded) {
        c->running = false;
        pthread_join(c->thread, NULL);
    }
    if (c->context) {
        dispatch_context_free(c->context);
    }
    if (c->dispatch) {
        dispatch_destroy(c->dispatch);
    }
    memset(c, 0, sizeof(*c));
}

bool driverProcess(long pid) {
    char path[48];
    snprintf(path, sizeof(path), "/proc/%ld/as", pid);
    const int fd = open(path, O_RDONLY);
    if (fd < 0) {
        return false;
    }
    union {
        procfs_debuginfo info;
        char space[sizeof(procfs_debuginfo) + 256];
    } map;
    memset(&map, 0, sizeof(map));
    const bool read = devctl(fd, DCMD_PROC_MAPDEBUG_BASE, &map, sizeof(map), NULL) == EOK;
    ::close(fd);
    map.space[sizeof(map.space) - 1] = 0;
    const char *base = read ? strrchr(map.info.path, '/') : NULL;
    return read && !strcmp(base ? base + 1 : map.info.path, kDriver);
}

} // namespace

AccessoryPort::Claim *claimDriver(const char *app) {
    static AccessoryPort::Claim claim; // one port per process
    AccessoryPort::Claim *c = &claim;
    memset(c, 0, sizeof(*c));
    for (unsigned i = 0; i < kPaths; ++i) {
        c->ids[i] = -1;
    }
    c->running = true;
    c->dispatch = dispatch_create();
    if (!c->dispatch) {
        nbt_logf("host %s: accessory: no driver claim (dispatch_create %d)", app, errno);
        freeClaim(c);
        return NULL;
    }
    // Only opens are refused (a spawn starts with one); anything else is
    // ENOSYS, which passes the request on to the file system.
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &c->connect, _RESMGR_IO_NFUNCS, &c->io);
    c->connect.open = &refuse;
    c->connect.unlink = NULL;
    c->connect.rename = NULL;
    c->connect.mknod = NULL;
    c->connect.readlink = NULL;
    c->connect.link = NULL;
    c->connect.mount = NULL;
    iofunc_attr_init(&c->attr, S_IFREG | 0555, NULL, NULL);
    resmgr_attr_t attr;
    memset(&attr, 0, sizeof(attr));
    attr.nparts_max = 1;
    attr.msg_max_size = 2048;
    unsigned attached = 0;
    for (unsigned i = 0; i < kPaths; ++i) {
        // _RESMGR_FLAG_SELF: so the check below sees the claim too.
        c->ids[i] = resmgr_attach(c->dispatch, &attr, kDriverPaths[i], _FTYPE_ANY,
                                  _RESMGR_FLAG_SELF, &c->connect, &c->io, &c->attr);
        attached += c->ids[i] != -1;
    }
    c->context = attached ? dispatch_context_alloc(c->dispatch) : NULL;
    c->threaded = c->context && pthread_create(&c->thread, NULL, &serve, c) == 0;
    if (!c->threaded) {
        nbt_logf("host %s: accessory: no driver claim (%u paths attached)", app, attached);
        freeClaim(c);
        return NULL;
    }
    // An open goes the way the launcher's spawn does: refused only if the
    // claim stands in front of the file.
    const int fd = open(kDriverPaths[0], O_RDONLY);
    const int why = fd < 0 ? errno : 0;
    if (fd >= 0) {
        ::close(fd);
    }
    if (why != EACCES) {
        nbt_logf("host %s: accessory: driver claim not effective (%d): stopping %s instead", app,
                 why, kDriver);
        freeClaim(c);
        return NULL;
    }
    nbt_logf("host %s: accessory: claimed %s: iDrive cannot start it while the application runs",
             app, kDriverPaths[0]);
    return c;
}

void releaseDriver(AccessoryPort::Claim *claim) {
    if (claim) {
        freeClaim(claim);
    }
}

int stopDrivers(const char *app, long signalled[4], uint64_t termAt[4]) {
    DIR *proc = opendir("/proc");
    long pids[4];
    unsigned count = 0;
    for (struct dirent *e = proc ? readdir(proc) : NULL; e && count < 4; e = readdir(proc)) {
        char *end = NULL;
        const long pid = strtol(e->d_name, &end, 10);
        if (end && !*end && pid > 1 && driverProcess(pid)) {
            pids[count++] = pid;
        }
    }
    if (proc) {
        closedir(proc);
    }
    const uint64_t now = nowMs();
    for (unsigned i = 0; i < count; ++i) {
        unsigned slot = 4;
        for (unsigned s = 0; s < 4 && slot == 4; ++s) {
            slot = signalled[s] == pids[i] ? s : 4;
        }
        if (slot == 4) {
            for (unsigned s = 0; s < 4 && slot == 4; ++s) {
                slot = signalled[s] == 0 ? s : 4;
            }
            if (slot == 4) {
                slot = 0;
            }
            signalled[slot] = pids[i];
            termAt[slot] = now;
            kill(static_cast<pid_t>(pids[i]), SIGTERM);
            nbt_logf("host %s: accessory: stopping %s (pid %ld)", app, kDriver, pids[i]);
        } else if (now >= termAt[slot] + kKillAfterMs) {
            kill(static_cast<pid_t>(pids[i]), SIGKILL);
            nbt_logf("host %s: accessory: %s (pid %ld) still there 2 s after SIGTERM: SIGKILL", app,
                     kDriver, pids[i]);
            termAt[slot] = now; // again in 2 s if it lingers
        }
    }
    for (unsigned s = 0; s < 4; ++s) {
        bool running = false;
        for (unsigned i = 0; i < count; ++i) {
            running = running || pids[i] == signalled[s];
        }
        if (!running) {
            signalled[s] = 0;
        }
    }
    return static_cast<int>(count);
}

#else // a desktop build: no driver; tests may pretend its path is claimed

struct AccessoryPort::Claim {
    int unused;
};

AccessoryPort::Claim *claimDriver(const char *) {
#ifdef NBT_TESTING
    static AccessoryPort::Claim pretend;
    const char *claim = getenv("NBT_TEST_ACCESSORY_CLAIM");
    if (claim && !strcmp(claim, "1")) {
        return &pretend;
    }
#endif
    return NULL;
}

void releaseDriver(AccessoryPort::Claim *) {
}

int stopDrivers(const char *, long *, uint64_t *) {
    return 0;
}

#endif

} // namespace usb
} // namespace nbt

#endif
