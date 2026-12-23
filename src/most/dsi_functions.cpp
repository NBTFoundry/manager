// SPDX-License-Identifier: MPL-2.0
// DSI through BMW's C functions (nbt/most/dsi_functions.hpp): the original NBT's
// libsys_dsi_base.so.2, whose layouts are in nbt/platform/dsi_abi.hpp (dsi_c_abi).
// Nothing of it builds for NBT Evo's CPU.
#include "nbt/most/dsi_functions.hpp"

#include "nbt/platform/build.hpp"
#if NBT_WAL_CODE

#include "nbt/core/mutex.hpp"
#include "nbt/log.h"
#include "nbt/platform/dsi_abi.hpp"
#include "nbt/platform/unit.hpp"

#include <dlfcn.h>
#include <new>
#include <pthread.h>
#include <stdio.h>
#include <string.h>

namespace nbt {
namespace most {
namespace dsi_functions {

namespace {

namespace abi = platform::dsi_c_abi;
static_assert(sizeof(void *) != 4 || (abi::kOnData == 0xd4 && abi::kStreamError == 0x14),
              "the unit's layout");
static_assert(abi::kOnData + sizeof(void *) <= abi::kClientBytes + abi::kClientMargin,
              "callbacks inside the client");

typedef int (*InitFn)();
typedef int (*ClientInitFn)(void *, const char *, const char *, int, int);
typedef int (*ClientRunFn)(void *);
typedef int (*SendRequestFn)(void *, unsigned, int, void *);
typedef int (*SetNotificationFn)(void *, unsigned);
typedef void (*OpenFn)(void *);
typedef int (*WriteFn)(void *, const void *, unsigned, unsigned);
typedef void (*CloseFn)(void *);
typedef int (*CreateIdFn)();

struct Library {
    void *handle;
    bool ready;
    InitFn init;
    ClientInitFn clientInit;
    ClientRunFn run;
    SendRequestFn send;
    SetNotificationFn notify;
    OpenFn open;
    WriteFn write;
    CloseFn close;
    CreateIdFn createId;
};

/* BMW's client struct first, so that a callback's pointer is the Client's. */
struct Client {
    uint64_t object[(abi::kClientBytes + abi::kClientMargin) / sizeof(uint64_t)];
    const DsiClient *owner;
    nbt_dsi_handlers handlers;
    core::Mutex sendLock;
    bool attached;
    char name[96];
};

const unsigned kClientsMax = 16;
core::StaticMutex tableLock = NBT_STATIC_MUTEX_INITIALIZER;
Library library;
/* Entries are added before their thread starts and never removed: the library
 * may call back on a client for as long as the process lives. */
Client *volatile clients[kClientsMax];
volatile unsigned clientCount = 0;

Client *byOwner(const DsiClient *owner) {
    const unsigned count = __sync_fetch_and_add(&clientCount, 0);
    for (unsigned i = 0; i < count && i < kClientsMax; ++i) {
        if (clients[i] && clients[i]->owner == owner) {
            return clients[i];
        }
    }
    return NULL;
}

Client *byObject(void *object) {
    const unsigned count = __sync_fetch_and_add(&clientCount, 0);
    for (unsigned i = 0; i < count && i < kClientsMax; ++i) {
        if (clients[i] && static_cast<void *>(clients[i]->object) == object) {
            return clients[i];
        }
    }
    return NULL;
}

template <typename T> bool resolve(T &function, const char *name) {
    void *symbol = dlsym(library.handle, name);
    memcpy(&function, &symbol, sizeof(function));
    return symbol != NULL;
}

/* Its group binds within itself: the libcpp-ne.so.4 under it would otherwise take our libstdc++'s
 * same-named functions and crash at exit (seen in the x86 QNX 6.5 VM). */
#ifdef RTLD_GROUP
const int kOpenFlags = RTLD_NOW | RTLD_LOCAL | RTLD_GROUP;
#else
const int kOpenFlags = RTLD_NOW | RTLD_LOCAL;
#endif

/* Under tableLock. A library that loads without every function is not tried again. */
bool load(const char *path) {
    if (library.handle) {
        return library.ready;
    }
    const char *const *paths = platform::unit().dsiLibraries;
    for (size_t i = 0; !library.handle && (path ? i == 0 : paths[i] != NULL); ++i) {
        const char *name = path ? path : paths[i];
        library.handle = dlopen(name, kOpenFlags);
        if (!library.handle) {
            const char *why = dlerror();
            nbt_logf("DSI library %s not loaded: %s", name, why ? why : "unknown error");
        }
    }
    if (!library.handle) {
        if (!path && !paths[0]) {
            nbt_logf("DSI: none on this unit; MOST features off");
        }
        return false;
    }
    library.ready =
        resolve(library.init, "DSIInit") && resolve(library.clientInit, "DSIClientInit") &&
        resolve(library.run, "DSIClientRun") && resolve(library.send, "DSIClientSendRequest") &&
        resolve(library.notify, "DSIClientSetNotification") && resolve(library.open, "DSIOpen") &&
        resolve(library.write, "DSIWrite") && resolve(library.close, "DSIClose") &&
        resolve(library.createId, "DSICreateId");
    if (!library.ready) {
        nbt_logf("DSI library symbols missing");
    }
    return library.ready;
}

void setCallback(Client *client, size_t offset, void *function) {
    memcpy(reinterpret_cast<unsigned char *>(client->object) + offset, &function, sizeof(function));
}

void *run(void *argument) {
    Client *client = static_cast<Client *>(argument);
    const int status = library.run(client->object);
    nbt_logf("DSI %s: client loop ended (%d)", client->name, status);
    return NULL;
}

uint32_t word(const void *base, size_t offset) {
    uint32_t value;
    memcpy(&value, static_cast<const unsigned char *>(base) + offset, sizeof(value));
    return value;
}

} // namespace

} // namespace dsi_functions
} // namespace most
} // namespace nbt

using nbt::most::dsi_functions::byObject;
using nbt::most::dsi_functions::Client;

extern "C" {

static void dsiFunctionsAttached(void *object) {
    Client *client = byObject(object);
    if (!client) {
        return;
    }
    {
        nbt::core::LockGuard lock(client->sendLock);
        client->attached = true;
    }
    if (client->handlers.attached) {
        client->handlers.attached(client->handlers.user);
    }
}

static void dsiFunctionsDetached(void *object) {
    Client *client = byObject(object);
    if (!client) {
        return;
    }
    {
        nbt::core::LockGuard lock(client->sendLock);
        client->attached = false;
    }
    if (client->handlers.detached) {
        client->handlers.detached(client->handlers.user);
    }
}

/* The stream after DSIClientDataResponse read the header: the payload is the
 * rest of its buffer (bounds checked as the capture shim checks Evo's). */
static void dsiFunctionsData(void *object, void *stream, const void *header, int token) {
    namespace abi = nbt::platform::dsi_c_abi;
    using nbt::most::dsi_functions::word;
    Client *client = byObject(object);
    (void)token;
    if (!client || !stream || !header || word(stream, abi::kStreamError)) {
        return;
    }
    const unsigned char *buffer;
    memcpy(&buffer, static_cast<const unsigned char *>(stream) + abi::kStreamBuffer,
           sizeof(buffer));
    const uint32_t capacity = word(stream, abi::kStreamCapacity);
    const uint32_t size = word(stream, abi::kStreamSize);
    const uint32_t read = word(stream, abi::kStreamRead);
    if (!buffer || size > capacity || read > size || size - read > NBT_DSI_PAYLOAD_MAX) {
        return;
    }
    const uint32_t type = word(header, 4), id = word(header, 8), sequence = word(header, 12);
    if (client->handlers.message) {
        client->handlers.message(type, id, sequence, buffer + read, size - read,
                                 client->handlers.user);
    } else if (client->handlers.data) {
        client->handlers.data(id, buffer + read, size - read, client->handlers.user);
    }
}

} // extern "C"

namespace nbt {
namespace most {
namespace dsi_functions {

int start(DsiClient *owner, const char *path, const char *interface, const char *role, int major,
          int minor, const nbt_dsi_handlers *handlers) {
    if (!owner || !handlers || !interface || !role) {
        return -1;
    }
    core::LockGuard lock(tableLock);
    if (byOwner(owner)) {
        return -1;
    }
    if (clientCount >= kClientsMax) {
        nbt_logf("DSI: %s.%s not started: %u clients already", role, interface, kClientsMax);
        return -1;
    }
    if (!load(path)) {
        return -1;
    }
    Client *client = new (std::nothrow) Client();
    if (!client) {
        return -1;
    }
    memset(client->object, 0, sizeof(client->object));
    client->owner = owner;
    client->handlers = *handlers;
    client->attached = false;
    snprintf(client->name, sizeof(client->name), "%s.%s", role, interface);
    (void)library.init();
    (void)library.clientInit(client->object, interface, role, major, minor);
    setCallback(client, abi::kOnAttached, (void *)(uintptr_t)&dsiFunctionsAttached);
    setCallback(client, abi::kOnDetached, (void *)(uintptr_t)&dsiFunctionsDetached);
    setCallback(client, abi::kOnData, (void *)(uintptr_t)&dsiFunctionsData);
    clients[clientCount] = client;
    __sync_fetch_and_add(&clientCount, 1);

    pthread_attr_t attributes;
    pthread_t thread;
    if (pthread_attr_init(&attributes)) {
        return -1;
    }
    const bool started = !pthread_attr_setstacksize(&attributes, 128 * 1024) &&
                         !pthread_attr_setdetachstate(&attributes, PTHREAD_CREATE_DETACHED) &&
                         !pthread_create(&thread, &attributes, run, client);
    pthread_attr_destroy(&attributes);
    return started ? 0 : -1; // not started: stays listed, never started again
}

bool attached(const DsiClient *owner) {
    Client *client = byOwner(owner);
    if (!client) {
        return false;
    }
    core::LockGuard lock(client->sendLock);
    return client->attached;
}

int request(const DsiClient *owner, unsigned id, const unsigned char *payload, size_t length) {
    uint64_t stream[abi::kStreamBytes / sizeof(uint64_t) + 8];
    Client *client = byOwner(owner);
    if (!client || (length && !payload) || length > NBT_DSI_PAYLOAD_MAX) {
        return -1;
    }
    core::LockGuard lock(client->sendLock);
    if (!client->attached) {
        return -1;
    }
    memset(stream, 0, sizeof(stream));
    library.open(stream);
    int result = -1;
    if (!length ||
        library.write(stream, payload, static_cast<unsigned>(length), 1) == (int)length) {
        result = library.send(client->object, id, library.createId(), stream) == -1 ? -1 : 0;
    }
    library.close(stream);
    return result;
}

int notify(const DsiClient *owner, uint32_t attribute) {
    Client *client = byOwner(owner);
    if (!client) {
        return -1;
    }
    core::LockGuard lock(client->sendLock);
    if (!client->attached) {
        return -1;
    }
    (void)library.notify(client->object, attribute);
    return 0;
}

} // namespace dsi_functions
} // namespace most
} // namespace nbt

#endif
