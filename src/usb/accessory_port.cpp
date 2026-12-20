// SPDX-License-Identifier: MPL-2.0
// AccessoryPort: io-usb's devices (nbt/usb/accessory_port.hpp). The AOA
// switch and the reset: accessory_switch.cpp; links: accessory_link.cpp.
#include "nbt/usb/accessory_port.hpp"

#if defined(__QNX__) || defined(NBT_USB_FAKE)
#include "accessory_internal.hpp"

#include "nbt/core/check.hpp"
#include "nbt/log.h"
#include "nbt/util.h"

#include <errno.h>
#include <new>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

namespace nbt {
namespace usb {

namespace {

const uint16_t kGoogle = 0x18d1, kFirstAccessory = 0x2d00, kLastAccessory = 0x2d05;
const uint64_t kPresentAtStartMs = 1000;

AccessoryPort *g_port = NULL; // libusbdi's callbacks carry no user pointer
int g_connectError = 0;       // the last usbd_connect failure logged

void onInsert(usbd_connection *, usbd_device_instance_t *instance) {
    if (g_port) {
        g_port->inserted(instance);
    }
}

void onRemove(usbd_connection *, usbd_device_instance_t *instance) {
    if (g_port) {
        g_port->removed(instance);
    }
}
} // namespace

uint64_t nowMs() {
    uint64_t now = 0;
    return nbt_monotonic_ms(&now) ? 0 : now;
}

bool isAccessory(const usbd_device_instance_t &i) {
    return i.ident.vendor == kGoogle && i.ident.device >= kFirstAccessory &&
           i.ident.device <= kLastAccessory;
}

AccessoryPort::AccessoryPort()
    : app_(), mutex_(), idle_(), connection_(NULL), table_(NULL), wake_(-1), connectedMs_(0),
      devices_(NULL), links_(NULL), claim_(NULL), drivers_(0), phones_(false), appleAllowed_(false),
      switchSent_(false), signalled_(), termAt_() {
    pthread_mutex_init(&mutex_, NULL);
    pthread_cond_init(&idle_, NULL);
}

AccessoryPort::~AccessoryPort() {
    stop();
    delete[] devices_;
    delete[] links_;
    pthread_cond_destroy(&idle_);
    pthread_mutex_destroy(&mutex_);
}

bool AccessoryPort::start(const char *app, int wake, bool phones) {
    const Usbdi *u = table();
    if (connection_ || (g_port && g_port != this) || !u) {
        return false;
    }
    phones_ = phones;
    appleAllowed_ = false;
    snprintf(app_, sizeof(app_), "%s", app);
    if (!devices_) {
        devices_ = new (std::nothrow) Device[kDevicesMax];
        links_ = new (std::nothrow) Link[NBT_ACCESSORY_LINKS];
        if (!devices_ || !links_) {
            return false;
        }
    }
    memset(devices_, 0, sizeof(Device) * kDevicesMax);
    memset(links_, 0, sizeof(Link) * NBT_ACCESSORY_LINKS);
    table_ = u;
    wake_ = wake;
    connectedMs_ = 0;
    switchSent_ = false;
    g_port = this;
    // Every device: accessories to open, others to switch.
    static usbd_device_ident_t every = {USBD_CONNECT_WILDCARD, USBD_CONNECT_WILDCARD,
                                        USBD_CONNECT_WILDCARD, USBD_CONNECT_WILDCARD,
                                        USBD_CONNECT_WILDCARD};
    static usbd_funcs_t funcs = {_USBDI_NFUNCS, &onInsert, &onRemove, NULL};
    usbd_connect_parm_t parm;
    memset(&parm, 0, sizeof(parm));
    parm.vusb = USB_VERSION;
    parm.vusbd = USBD_VERSION;
    parm.ident = &every;
    parm.funcs = &funcs;
    parm.connect_wait = 1;
    usbd_connection *connection = NULL;
    const int r = u->connect(&parm, &connection);
    if (r) {
        if (r != g_connectError) { // each failure once, not each retry (no USB stack: every 2 s)
            nbt_logf("host %s: accessory: usbd_connect failed (%d)", app_, r);
        }
        g_connectError = r;
        g_port = NULL;
        return false;
    }
    g_connectError = 0;
    pthread_mutex_lock(&mutex_);
    connection_ = connection;
    connectedMs_ = nowMs();
    pthread_mutex_unlock(&mutex_);
    claim_ = claimDriver(app_);
    return true;
}

void AccessoryPort::stop() {
    if (!connection_) {
        return;
    }
    for (unsigned i = 0; i < NBT_ACCESSORY_LINKS; ++i) {
        close(i);
    }
    releaseDriver(claim_);
    claim_ = NULL;
    NBT_CHECK(api(table_).disconnect(static_cast<usbd_connection *>(connection_)) == 0);
    pthread_mutex_lock(&mutex_);
    connection_ = NULL;
    pthread_mutex_unlock(&mutex_);
    g_port = NULL;
}

void AccessoryPort::signal() {
    const char byte = 0;
    if (wake_ >= 0 && ::write(wake_, &byte, 1) < 0) {
        // full: the pump is behind and looks at everything anyway
    }
}

AccessoryPort::Device *AccessoryPort::device(const char *key) {
    for (unsigned i = 0; i < kDevicesMax; ++i) {
        if (devices_[i].used && !strcmp(devices_[i].key, key)) {
            return &devices_[i];
        }
    }
    return NULL;
}

void AccessoryPort::inserted(const void *instance) {
    const usbd_device_instance_t &i = *static_cast<const usbd_device_instance_t *>(instance);
    char key[NBT_ACCESSORY_KEY_MAX + 1];
    snprintf(key, sizeof(key), "usb%u.%u.%u", static_cast<unsigned>(i.path),
             static_cast<unsigned>(i.devno), static_cast<unsigned>(i.generation));
    pthread_mutex_lock(&mutex_);
    const uint64_t now = nowMs();
    Device *d = device(key);
    for (unsigned n = 0; !d && n < kDevicesMax; ++n) {
        d = devices_[n].used ? NULL : &devices_[n];
    }
    if (d && !d->used) {
        memset(d, 0, sizeof(*d));
        d->used = true;
        d->instance = i;
        memcpy(d->key, key, sizeof(key));
        d->pluggedMs = now;
        d->accessory = isAccessory(i) || (phones_ && i.ident.vendor == 0x05ac);
        d->presentAtStart = d->accessory && !switchSent_ &&
                            (!connectedMs_ || now < connectedMs_ + kPresentAtStartMs);
        d->last = -1;
        nbt_logf("host %s: accessory: USB %s %04x:%04x class %02x plugged in%s", app_, key,
                 static_cast<unsigned>(i.ident.vendor), static_cast<unsigned>(i.ident.device),
                 static_cast<unsigned>(i.ident.dclass),
                 d->presentAtStart ? " (accessory mode before we started)" : "");
    }
    pthread_mutex_unlock(&mutex_);
    signal();
}

void AccessoryPort::removed(const void *instance) {
    const usbd_device_instance_t &i = *static_cast<const usbd_device_instance_t *>(instance);
    pthread_mutex_lock(&mutex_);
    for (unsigned n = 0; n < kDevicesMax; ++n) {
        Device &d = devices_[n];
        if (d.used && d.instance.path == i.path && d.instance.devno == i.devno &&
            d.instance.generation == i.generation) {
            for (unsigned l = 0; l < NBT_ACCESSORY_LINKS; ++l) {
                if (links_[l].used && !strcmp(links_[l].key, d.key)) {
                    finish(links_[l], NBT_ACCESSORY_NO_DEVICE, "unplugged");
                }
            }
            nbt_logf("host %s: accessory: USB %s unplugged", app_, d.key);
            d.used = false;
        }
    }
    pthread_mutex_unlock(&mutex_);
    signal();
}

void AccessoryPort::restart() {
    for (unsigned link = 0; link < NBT_ACCESSORY_LINKS; ++link) {
        close(link);
    }
    pthread_mutex_lock(&mutex_);
    for (unsigned n = 0; devices_ && n < kDevicesMax; ++n) {
        devices_[n].presentAtStart = devices_[n].used && devices_[n].accessory;
    }
    switchSent_ = false;
    pthread_mutex_unlock(&mutex_);
}

size_t AccessoryPort::accessories(AccessoryInfo *out, size_t max) {
    size_t count = 0;
    pthread_mutex_lock(&mutex_);
    const uint64_t now = nowMs();
    for (unsigned n = 0; connection_ && n < kDevicesMax && count < max; ++n) {
        const Device &d = devices_[n];
        const bool apple = d.instance.ident.vendor == 0x05ac;
        if (!d.used || !d.accessory || (apple && !appleAllowed_) ||
            !(apple || claim_ || (drivers_ == 0 && now >= d.pluggedMs + kDriverGraceMs))) {
            continue;
        }
        memcpy(out[count].key, d.key, sizeof(d.key));
        out[count].vendor = static_cast<uint16_t>(d.instance.ident.vendor);
        out[count].product = static_cast<uint16_t>(d.instance.ident.device);
        out[count].presentAtStart = d.presentAtStart;
        ++count;
    }
    pthread_mutex_unlock(&mutex_);
    return count;
}

void AccessoryPort::allowApple(bool allow) {
    pthread_mutex_lock(&mutex_);
    appleAllowed_ = phones_ && allow;
    pthread_mutex_unlock(&mutex_);
}

void AccessoryPort::tick() {
    pthread_mutex_lock(&mutex_);
    bool plugged = false;
    for (unsigned n = 0; devices_ && n < kDevicesMax; ++n) {
        plugged = plugged || (devices_[n].used && isAccessory(devices_[n].instance));
    }
    const bool due = connection_ && plugged && !claim_;
    pthread_mutex_unlock(&mutex_);
    const int drivers = due ? stopDrivers(app_, signalled_, termAt_) : 0;
    pthread_mutex_lock(&mutex_);
    const bool changed = drivers != drivers_;
    drivers_ = drivers;
    pthread_mutex_unlock(&mutex_);
    if (changed) {
        signal(); // an accessory waiting for the driver to go may be ready now
    }
}

} // namespace usb
} // namespace nbt

#endif