// SPDX-License-Identifier: MPL-2.0
#include "dsi_clients.hpp"

#include <new>
#include <string.h>

namespace nbt {
namespace process {
namespace dsi {
namespace {

const unsigned kServicesMax = NBT_DSI_RULES;
DsiService::Service *services[kServicesMax];
unsigned serviceCount = 0;

void serviceAttached(void *user) {
    DsiService::Service *s = static_cast<DsiService::Service *>(user);
    core::LockGuard lock(servicesLock);
    s->attached = true;
    if (s->owner) {
        s->owner->attached(s->slot, true);
    }
}

void serviceDetached(void *user) {
    DsiService::Service *s = static_cast<DsiService::Service *>(user);
    core::LockGuard lock(servicesLock);
    s->attached = false;
    if (s->owner) {
        s->owner->attached(s->slot, false);
    }
}

void serviceMessage(uint32_t type, uint32_t id, uint32_t sequence, const unsigned char *payload,
                    uint32_t length, void *user) {
    DsiService::Service *s = static_cast<DsiService::Service *>(user);
    core::LockGuard lock(servicesLock);
    if (s->owner) {
        s->owner->message(s->slot, type, id, sequence, payload, length);
    }
}

} // namespace

core::StaticMutex servicesLock = NBT_STATIC_MUTEX_INITIALIZER;

DsiService::Service *serviceNamed(const char *name) {
    for (unsigned i = 0; i < serviceCount; ++i) {
        if (!strcmp(services[i]->name, name)) {
            return services[i];
        }
    }
    if (serviceCount == kServicesMax || strlen(name) > NBT_DSI_NAME_MAX) {
        return NULL;
    }
    DsiService::Service *s = new (std::nothrow) DsiService::Service();
    if (s) {
        memset(s, 0, sizeof(*s));
        memcpy(s->name, name, strlen(name) + 1);
        services[serviceCount++] = s;
    }
    return s;
}

nbt_dsi_handlers handlers(DsiService::Service *service) {
    nbt_dsi_handlers h;
    memset(&h, 0, sizeof(h));
    h.attached = serviceAttached;
    h.detached = serviceDetached;
    h.message = serviceMessage;
    h.user = service;
    return h;
}

} // namespace dsi
} // namespace process
} // namespace nbt
