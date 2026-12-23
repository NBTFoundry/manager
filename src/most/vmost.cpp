// SPDX-License-Identifier: MPL-2.0
// MOST through vmostd (nbt/most/vmost.hpp): BMW's libvmostclient, driven as its own example
// program does. Messages arrive on the library's thread, everything else is handed to the
// handlers on ours: a request made there never waits for the library's thread to be free.
#ifndef __QNX__

#include "vmost_client.hpp"

#include "nbt/log.h"
#include "nbt/most/codec.hpp"
#include "nbt/platform/unit.hpp"

#include <dlfcn.h>
#include <new>
#include <pthread.h>
#include <string.h>
#include <time.h>
#include <type_traits>

namespace nbt {
namespace most {
namespace vmost {
namespace {

const uint32_t kClientId = 1;
const size_t kMessageMax = 4 + 32 + NBT_MOST_JOIN_MAX;
const unsigned kStepMs = 20, kAskAgainMs = 1000; // of serve()

core::StaticMutex startLock = NBT_STATIC_MUTEX_INITIALIZER;
std::aligned_storage<sizeof(Client), alignof(Client)>::type storage;
Client *volatile started = NULL;

Client *of(const DsiClient *owner) {
    Client *client = started;
    return client && client->owner == owner ? client : NULL;
}

void give(Client &client, uint32_t id, const uint8_t *payload, size_t length) {
    core::LockGuard guard(client.turn);
    if (client.handlers.data) {
        client.handlers.data(id, payload, static_cast<uint32_t>(length), client.handlers.user);
    }
}

/* On the library's thread. */
void received(const Message *message, void *user) {
    Client &client = *static_cast<Client *>(user);
    if (!message || message->channel || (message->length && !message->data)) {
        return;
    }
    const uint16_t function = message->function & 0xfff;
    if ((message->fblock << 8 | message->inst) == kRegistryKey && function == kRegistryFunction &&
        message->op == 12) {
        core::LockGuard guard(client.lock);
        client.registryBytes = message->length < sizeof(client.registry) ? message->length & ~3u
                                                                         : sizeof(client.registry);
        memcpy(client.registry, message->data, client.registryBytes);
        client.registryDue = client.controlsDue = true;
    }
    uint8_t payload[kMessageMax];
    const long length =
        Codec::processMessage(kClientId, message->device, 0, message->fblock, message->inst,
                              function, static_cast<uint8_t>(message->op), 0, message->data,
                              message->length, payload, sizeof(payload));
    if (length > 0) {
        put32(payload + 8, 2); // received (nbt_most_class), where a request says "to send"
        give(client, NBT_MOST_INFO_MESSAGE, payload + 4, static_cast<size_t>(length) - 4);
    }
}

bool take(core::Mutex &lock, bool &flag) {
    core::LockGuard guard(lock);
    const bool was = flag;
    flag = false;
    return was;
}

void pause(long ms) {
    const struct timespec step = {ms / 1000, ms % 1000 * 1000000};
    (void)nanosleep(&step, NULL);
}

void serve(Client &client, uint16_t own) {
    {
        core::LockGuard guard(client.lock);
        client.attached = true;
        client.replyDue = client.commDue = client.registryDue = client.controlsDue = false;
        client.keyCount = client.registryBytes = 0;
    }
    if (client.handlers.attached) {
        core::LockGuard guard(client.turn);
        client.handlers.attached(client.handlers.user);
    }
    (void)client.shadow(kRegistryKey >> 8, kRegistryKey & 0xff);
    bool known = false; // the registry
    unsigned ms = 0;
    while (*client.connected) {
        if (take(client.lock, client.replyDue)) {
            uint8_t reply[8] = {};
            put32(reply, kClientId);
            put16(reply + 4, own);
            give(client, NBT_MOST_INFO_CLIENT, reply, sizeof(reply));
        }
        if (take(client.lock, client.commDue)) {
            uint8_t state[4];
            put32(state, NBT_MOST_COMM_OK);
            give(client, NBT_MOST_ATTR_COMM_STATE, state, sizeof(state));
        }
        if (take(client.lock, client.registryDue)) {
            known = true;
            uint8_t payload[4 + sizeof(client.registry)];
            give(client, NBT_MOST_ATTR_REGISTRY, payload,
                 registryPayload(client, payload, sizeof(payload)));
        }
        if (take(client.lock, client.controlsDue)) {
            askReports(client);
        }
        if (!known && ms % kAskAgainMs == 0) {
            askRegistry(client, ms / kAskAgainMs);
        }
        pause(kStepMs);
        ms += kStepMs;
    }
    {
        core::LockGuard guard(client.lock);
        client.attached = false;
    }
    if (client.handlers.detached) {
        core::LockGuard guard(client.turn);
        client.handlers.detached(client.handlers.user);
    }
}

void *run(void *argument) {
    Client &client = *static_cast<Client *>(argument);
    bool told = false;
    for (;;) {
        uint16_t own = 0;
        const int refused = client.connect(received, &client, 1);
        if (!refused) {
            while (*client.connected && (client.address(&own) || !own)) {
                pause(500);
            }
            told = false;
            serve(client, own);
        } else if (!told) {
            told = true;
            nbt_logf("MOST: vmostd not reached (%d); tried again", refused);
        }
        pause(1000);
    }
}

template <typename T> bool resolve(void *library, T &function, const char *name) {
    void *symbol = dlsym(library, name);
    memcpy(&function, &symbol, sizeof(function));
    return symbol != NULL;
}

bool load(Client &client, const char *path) {
    const char *name = path ? path : platform::unit().mostLibraries[0];
    void *library = dlopen(name, RTLD_NOW | RTLD_LOCAL);
    if (!library) {
        const char *why = dlerror();
        nbt_logf("MOST library %s not loaded: %s", name, why ? why : "unknown error");
        return false;
    }
    if (!resolve(library, client.connect, "vmostConnect") ||
        !resolve(library, client.shadow, "vmostFblockShadowRegister") ||
        !resolve(library, client.send, "vmostMostMsgSend") ||
        !resolve(library, client.address, "vmostOwnAddrGet") ||
        !resolve(library, client.connected, "connected")) {
        nbt_logf("MOST library symbols missing");
        return false;
    }
    return true;
}

bool runThread(Client &client) {
    pthread_attr_t attributes;
    pthread_t thread;
    if (pthread_attr_init(&attributes)) {
        return false;
    }
    const bool ok = !pthread_attr_setstacksize(&attributes, 128 * 1024) &&
                    !pthread_attr_setdetachstate(&attributes, PTHREAD_CREATE_DETACHED) &&
                    !pthread_create(&thread, &attributes, run, &client);
    pthread_attr_destroy(&attributes);
    return ok;
}

uint32_t le32(const unsigned char *p) {
    return static_cast<uint32_t>(p[0] | p[1] << 8 | p[2] << 16) | static_cast<uint32_t>(p[3]) << 24;
}

} // namespace

int start(DsiClient *owner, const char *path, const char *interface, const char *, int, int,
          const nbt_dsi_handlers *handlers) {
    if (!handlers || !interface || strcmp(interface, NBT_MOST_INTERFACE)) {
        return -1; // no DSI on this unit
    }
    core::LockGuard guard(startLock);
    if (started) {
        return -1;
    }
    Client &client = *new (&storage) Client(); // never freed: the library calls back on it
    if (!load(client, path)) {
        return -1;
    }
    client.owner = owner;
    client.handlers = *handlers;
    started = &client;
    if (!runThread(client)) {
        started = NULL;
        return -1;
    }
    return 0;
}

bool attached(const DsiClient *owner) {
    Client *client = of(owner);
    if (!client) {
        return false;
    }
    core::LockGuard guard(client->lock);
    return client->attached;
}

int request(const DsiClient *owner, unsigned id, const unsigned char *payload, size_t length) {
    Client *client = of(owner);
    if (!client || !attached(owner) || (length && !payload)) {
        return -1;
    }
    if (id == NBT_MOST_REQ_REGISTER_CLIENT) {
        core::LockGuard guard(client->lock);
        client->replyDue = true;
        return 0;
    }
    if (id == NBT_MOST_REQ_REGISTER_CONTROLS) {
        const uint32_t count = length < 8 ? 0 : le32(payload + 4);
        if (!count || count > kKeysMax || length < 8 + 2 * count) {
            return -1;
        }
        core::LockGuard guard(client->lock);
        for (uint32_t i = 0; i < count; ++i) {
            client->keys[i] = static_cast<uint16_t>(payload[8 + 2 * i] | payload[9 + 2 * i] << 8);
        }
        client->keyCount = count;
        client->controlsDue = true;
        return 0;
    }
    if (id == NBT_MOST_REQ_UNREGISTER_CONTROLS) {
        return 0; // iDrive has the controller all along here: nothing to give back
    }
    nbt_most_message out;
    if (id != NBT_MOST_REQ_PROCESS_MESSAGE || length < 4 ||
        Codec::parseAny(payload + 4, length - 4, &out) < 0 || out.length > 0xffff) {
        return -1;
    }
    if (out.fkt == kNotification && out.length && out.data[0] >= 2) {
        return 0; // "no longer": the address is the unit's, so iDrive's reports would end too
    }
    const Message message = {out.dst,
                             out.fblock,
                             out.inst,
                             out.fkt,
                             out.op,
                             static_cast<uint16_t>(out.length),
                             const_cast<uint8_t *>(out.data),
                             0};
    return client->send(&message) ? -1 : 0;
}

int notify(const DsiClient *owner, uint32_t attribute) {
    Client *client = of(owner);
    if (!client || !attached(owner)) {
        return -1;
    }
    core::LockGuard guard(client->lock);
    if (attribute == NBT_MOST_ATTR_COMM_STATE) {
        client->commDue = true;
    } else if (attribute == NBT_MOST_ATTR_REGISTRY) {
        client->registryDue = client->registryBytes != 0;
    }
    return 0;
}

} // namespace vmost
} // namespace most
} // namespace nbt

#endif
