// SPDX-License-Identifier: MPL-2.0
// AccessoryPort's links: the bulk pair of an accessory opened, ended and
// closed. Its transfers: accessory_transfer.cpp.
#include "nbt/usb/accessory_port.hpp"

#if defined(__QNX__) || defined(NBT_USB_FAKE)
#include "accessory_internal.hpp"

#include "nbt/log.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

namespace nbt {
namespace usb {

namespace {

const uint8_t kAdbSubclass = 0x42; // the adb interface of 2d01, 2d03 and 2d05
const unsigned kCloseWaitMs = 3000;

/* The bulk pair of one interface; false when it has none. */
bool openPair(const Usbdi &u, usbd_device *device, uint8_t config, uint8_t iface, usbd_pipe *&in,
              usbd_pipe *&out, unsigned &maxPacket, bool apple) {
    usbd_desc_node *node = NULL;
    usbd_interface_descriptor_t *d = u.interface_descriptor(device, config, iface, 0, &node);
    if (!d || d->bInterfaceSubClass == kAdbSubclass ||
        (apple && (d->bInterfaceClass != 0xff || d->bInterfaceSubClass != 0xfe ||
                   d->bInterfaceProtocol != 2))) {
        return false;
    }
    usbd_endpoint_descriptor_t *found[2] = {NULL, NULL}; // in, out
    auto take = [&found](usbd_endpoint_descriptor_t *ep) {
        if (ep && ep->bLength >= 7 && (ep->bmAttributes & 3) == USB_ATTRIB_BULK &&
            ep->wMaxPacketSize) {
            usbd_endpoint_descriptor_t *&slot =
                found[ep->bEndpointAddress & USB_ENDPOINT_IN ? 0 : 1];
            slot = slot ? slot : ep;
        }
    };
    for (int i = 0; i < 16 && !(found[0] && found[1]); ++i) {
        usbd_descriptors_t *e = u.parse_descriptors(device, node, USB_DESC_ENDPOINT, i, NULL);
        if (!e) {
            break;
        }
        take(&e->endpoint);
    }
    // The car's walk under an interface gave only its first endpoint (dev122).
    for (uint8_t n = 1; n < 16 && !(found[0] && found[1]); ++n) {
        take(u.endpoint_descriptor(device, config, iface, 0, static_cast<uint8_t>(0x80 | n), NULL));
        take(u.endpoint_descriptor(device, config, iface, 0, n, NULL));
    }
    if (!found[0] || !found[1]) {
        return false;
    }
    if (u.open_pipe(device, reinterpret_cast<usbd_descriptors_t *>(found[0]), &in)) {
        in = NULL;
        return false;
    }
    if (u.open_pipe(device, reinterpret_cast<usbd_descriptors_t *>(found[1]), &out)) {
        u.close_pipe(in);
        in = out = NULL;
        return false;
    }
    maxPacket = found[1]->wMaxPacketSize;
    return true;
}

/* An iPhone's mux interface (ff/fe/02) in one configuration. */
bool hasMux(const Usbdi &u, usbd_device *device, uint8_t config) {
    for (uint8_t iface = 0; iface < 16; ++iface) {
        usbd_desc_node *node = NULL;
        usbd_interface_descriptor_t *d = u.interface_descriptor(device, config, iface, 0, &node);
        if (d && d->bInterfaceClass == 0xff && d->bInterfaceSubClass == 0xfe &&
            d->bInterfaceProtocol == 2) {
            return true;
        }
    }
    return false;
}

const uint8_t kMuxSelectsMax = 3; // per plugging in: iDrive's own driver may select its own back

} // namespace

AccessoryPort::Link *AccessoryPort::linkOf(unsigned link) {
    return links_ && link < NBT_ACCESSORY_LINKS && links_[link].used ? &links_[link] : NULL;
}

uint8_t AccessoryPort::open(unsigned link, const char *key) {
    pthread_mutex_lock(&mutex_);
    Device *d = connection_ && link < NBT_ACCESSORY_LINKS ? device(key) : NULL;
    bool taken = false;
    for (unsigned l = 0; d && l < NBT_ACCESSORY_LINKS; ++l) {
        taken = taken || (links_[l].used && !strcmp(links_[l].key, key));
    }
    const bool busy = !d || links_[link].used || taken;
    usbd_device_instance_t instance;
    if (d) {
        instance = d->instance;
    }
    const bool accessory = d && d->accessory;
    uint8_t muxConfig = d ? d->muxConfig : 0, muxSelects = d ? d->muxSelects : 0;
    const bool appleAllowed = appleAllowed_;
    void *connection = connection_;
    pthread_mutex_unlock(&mutex_);
    if (!accessory) {
        return NBT_ACCESSORY_NO_DEVICE;
    }
    if (busy) {
        return NBT_ACCESSORY_BUSY;
    }
    const Usbdi &u = api(table_);
    Link &l = links_[link];
    memset(&l, 0, sizeof(l));
    l.port = this;
    l.index = link;
    memcpy(l.key, key, strlen(key) + 1);
    if (u.attach(static_cast<usbd_connection *>(connection), &instance, 0, &l.device)) {
        l.device = NULL;
        nbt_logf("host %s: accessory: USB %s: usbd_attach failed", app_, key);
        return NBT_ACCESSORY_IO;
    }
    const bool apple = instance.ident.vendor == 0x05ac;
    if (apple && !appleAllowed) {
        freeLink(l);
        return NBT_ACCESSORY_NO_DEVICE;
    }
    uint8_t config = static_cast<uint8_t>(instance.config ? instance.config : 1);
    bool paired = false;
    if (apple) {
        // The configuration we selected earlier, else the one io-usb reported.
        config = muxConfig ? muxConfig : static_cast<uint8_t>(instance.config);
        const bool here = config && hasMux(u, l.device, config);
        for (uint8_t iface = 0; here && iface < 16 && !paired; ++iface) {
            paired = openPair(u, l.device, config, iface, l.in, l.out, l.maxPacket, true);
        }
        // iDrive's iPod driver selects a configuration without the mux
        // interface (or selected its own back): select the lowest that has it.
        if (!paired && (!here || muxConfig)) {
            usbd_device_descriptor_t *dd = u.device_descriptor(l.device, NULL);
            const unsigned configs = dd && dd->bNumConfigurations < 8 ? dd->bNumConfigurations : 8;
            uint8_t target = 0;
            for (unsigned c = 1; c <= configs && !target; ++c) {
                target = hasMux(u, l.device, static_cast<uint8_t>(c)) ? static_cast<uint8_t>(c) : 0;
            }
            if (!target) {
                nbt_logf("host %s: accessory: USB %s: no mux interface in its %u configurations "
                         "(now %u)",
                         app_, key, configs, static_cast<unsigned>(instance.config));
            } else if (muxSelects >= kMuxSelectsMax) {
                if (muxSelects == kMuxSelectsMax) {
                    ++muxSelects;
                    nbt_logf("host %s: accessory: USB %s: configuration %u did not hold; left "
                             "alone until it is plugged in again",
                             app_, key, static_cast<unsigned>(target));
                }
            } else {
                const int rc = u.select_config(l.device, target);
                ++muxSelects;
                nbt_logf("host %s: accessory: USB %s: configuration %u of %u selected for its mux "
                         "interface (was %u, try %u): %s",
                         app_, key, static_cast<unsigned>(target), configs,
                         static_cast<unsigned>(instance.config), static_cast<unsigned>(muxSelects),
                         rc ? strerror(rc) : "ok");
                if (!rc) {
                    muxConfig = config = target;
                    for (uint8_t iface = 0; iface < 16 && !paired; ++iface) {
                        paired =
                            openPair(u, l.device, config, iface, l.in, l.out, l.maxPacket, true);
                    }
                }
            }
            pthread_mutex_lock(&mutex_);
            Device *again = device(key);
            if (again) {
                again->muxConfig = muxConfig;
                again->muxSelects = muxSelects;
            }
            pthread_mutex_unlock(&mutex_);
        }
    }
    for (uint8_t iface = 0; !apple && iface < 16 && !paired; ++iface) {
        paired = openPair(u, l.device, config, iface, l.in, l.out, l.maxPacket, false);
    }
    bool memory = paired;
    for (unsigned s = 0; memory && s < kRxSlots; ++s) {
        Slot &slot = l.slots[s];
        slot.port = this;
        slot.link = link;
        slot.urb = u.alloc_urb(NULL);
        slot.buffer = static_cast<uint8_t *>(u.alloc(kRxBuffer));
        memory = slot.urb && slot.buffer;
    }
    l.txUrb = memory ? u.alloc_urb(NULL) : NULL;
    l.txBuffer = l.txUrb ? static_cast<uint8_t *>(u.alloc(kTxBuffer)) : NULL;
    if (!l.txBuffer) {
        nbt_logf("host %s: accessory: USB %s: %s", app_, key,
                 paired ? "out of USB transfer memory" : "no bulk in/out pair");
        freeLink(l);
        return NBT_ACCESSORY_IO;
    }
    l.zlpOk = true;
    pthread_mutex_lock(&mutex_);
    l.used = true;
    pthread_mutex_unlock(&mutex_);
    nbt_logf("host %s: accessory: USB %s open as link %u (packets of %u)", app_, key, link,
             l.maxPacket);
    return NBT_ACCESSORY_OK;
}
void AccessoryPort::finish(Link &l, uint8_t reason, const char *why) {
    if (l.ending) {
        return;
    }
    l.ending = true;
    l.reason = reason;
    snprintf(l.why, sizeof(l.why), "%s", why);
}

void AccessoryPort::abort(unsigned link) {
    pthread_mutex_lock(&mutex_);
    Link *l = linkOf(link);
    if (l) {
        finish(*l, NBT_ACCESSORY_OK, "closed by the application");
    }
    pthread_mutex_unlock(&mutex_);
    if (l) {
        api(table_).abort_pipe(l->in);
        api(table_).abort_pipe(l->out);
    }
}

bool AccessoryPort::ended(unsigned link, uint8_t &reason, char *why, size_t size) {
    const uint8_t *data;
    size_t n;
    uint32_t sequence;
    if (received(link, data, n, sequence)) {
        return false; // what was read first
    }
    pthread_mutex_lock(&mutex_);
    Link *l = linkOf(link);
    const bool now = l && l->ending && !l->told;
    if (now) {
        l->told = true;
        reason = l->reason;
        snprintf(why, size, "%s", l->why);
    }
    pthread_mutex_unlock(&mutex_);
    return now;
}

void AccessoryPort::close(unsigned link) {
    pthread_mutex_lock(&mutex_);
    Link *l = linkOf(link);
    pthread_mutex_unlock(&mutex_);
    if (!l) {
        return;
    }
    abort(link);
    pthread_mutex_lock(&mutex_);
    struct timespec until;
    clock_gettime(CLOCK_REALTIME, &until);
    until.tv_sec += kCloseWaitMs / 1000;
    while (l->outstanding && pthread_cond_timedwait(&idle_, &mutex_, &until) != ETIMEDOUT) {
    }
    const unsigned left = l->outstanding;
    l->used = false;
    pthread_mutex_unlock(&mutex_);
    if (left) {
        // io-usb still holds transfers into these buffers: they are left alone.
        nbt_logf("host %s: accessory: link %u: %u USB transfers never finished", app_, link, left);
        return;
    }
    freeLink(*l);
    nbt_logf("host %s: accessory: link %u closed", app_, link);
}

void AccessoryPort::freeLink(Link &l) {
    const Usbdi &u = api(table_);
    for (unsigned s = 0; s < kRxSlots; ++s) {
        if (l.slots[s].urb) {
            u.free_urb(l.slots[s].urb);
        }
        if (l.slots[s].buffer) {
            u.free(l.slots[s].buffer);
        }
    }
    if (l.txUrb) {
        u.free_urb(l.txUrb);
    }
    if (l.txBuffer) {
        u.free(l.txBuffer);
    }
    if (l.in) {
        u.close_pipe(l.in);
    }
    if (l.out) {
        u.close_pipe(l.out);
    }
    if (l.device) {
        u.detach(l.device);
    }
    memset(&l, 0, sizeof(l));
}

} // namespace usb
} // namespace nbt

#endif
