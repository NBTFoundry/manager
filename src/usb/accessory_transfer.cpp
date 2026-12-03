// SPDX-License-Identifier: MPL-2.0
// AccessoryPort's transfers on a link: several reads queued so a burst always
// has somewhere to land, one write at a time with a zero-length transfer after
// a multiple of the packet size.
#include "nbt/usb/accessory_port.hpp"

#if defined(__QNX__) || defined(NBT_USB_FAKE)
#include "accessory_internal.hpp"

#include "nbt/log.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

namespace nbt {
namespace usb {

namespace {

void onRead(usbd_urb *urb, usbd_pipe *, void *slot) {
    AccessoryPort::rxDone(urb, slot);
}

void onWrite(usbd_urb *urb, usbd_pipe *, void *link) {
    AccessoryPort::txDone(urb, link);
}
} // namespace

bool AccessoryPort::submit(Link &l, Slot &s) {
    const Usbdi &u = api(table_);
    s.sequence = l.nextSubmit;
    u.setup_bulk(s.urb, URB_DIR_IN | URB_SHORT_XFER_OK, s.buffer, kRxBuffer);
    s.busy = true;
    s.done = false;
    ++l.outstanding;
    if (u.io(s.urb, l.in, &onRead, &s, USBD_TIME_INFINITY)) {
        s.busy = false;
        --l.outstanding;
        finish(l, NBT_ACCESSORY_IO, "queueing a USB read failed");
        return false;
    }
    ++l.nextSubmit;
    return true;
}

bool AccessoryPort::receive(unsigned link) {
    pthread_mutex_lock(&mutex_);
    Link *l = linkOf(link);
    bool ok = l && !l->receiving && !l->ending;
    if (ok) {
        l->receiving = true;
        for (unsigned s = 0; ok && s < kRxSlots; ++s) {
            ok = submit(*l, l->slots[s]);
        }
    }
    pthread_mutex_unlock(&mutex_);
    return ok;
}

void AccessoryPort::rxDone(void *urb, void *opaque) {
    Slot &s = *static_cast<Slot *>(opaque);
    AccessoryPort &port = *s.port;
    uint32_t status = 0, length = 0;
    api(port.table_).urb_status(static_cast<usbd_urb *>(urb), &status, &length);
    pthread_mutex_lock(&port.mutex_);
    Link &l = port.links_[s.link];
    s.busy = false;
    s.done = true;
    s.ok = (status & USBD_URB_STATUS_MASK) == USBD_STATUS_CMP;
    s.length = s.ok && length <= kRxBuffer ? length : 0;
    --l.outstanding;
    if (!s.ok) {
        char why[64];
        snprintf(why, sizeof(why), "a USB read failed (status 0x%08x)",
                 static_cast<unsigned>(status));
        port.finish(l, NBT_ACCESSORY_IO, why);
    }
    pthread_cond_broadcast(&port.idle_);
    pthread_mutex_unlock(&port.mutex_);
    port.signal();
}

bool AccessoryPort::received(unsigned link, const uint8_t *&data, size_t &size,
                             uint32_t &sequence) {
    pthread_mutex_lock(&mutex_);
    Link *l = linkOf(link);
    bool ready = false;
    for (unsigned s = 0; l && s < kRxSlots && !ready; ++s) {
        Slot &slot = l->slots[s];
        if (slot.done && slot.ok && slot.sequence == l->nextDeliver) {
            data = slot.buffer;
            size = slot.length;
            sequence = slot.sequence;
            ready = true;
        }
    }
    pthread_mutex_unlock(&mutex_);
    return ready;
}

void AccessoryPort::release(unsigned link) {
    pthread_mutex_lock(&mutex_);
    Link *l = linkOf(link);
    for (unsigned s = 0; l && s < kRxSlots; ++s) {
        Slot &slot = l->slots[s];
        if (slot.done && slot.sequence == l->nextDeliver) {
            slot.done = false;
            ++l->nextDeliver;
            if (l->receiving && !l->ending) {
                submit(*l, slot);
            }
            break;
        }
    }
    pthread_mutex_unlock(&mutex_);
}

uint8_t AccessoryPort::write(unsigned link, const uint8_t *data, size_t size) {
    pthread_mutex_lock(&mutex_);
    Link *l = linkOf(link);
    uint8_t reason = !l                          ? NBT_ACCESSORY_NOT_OPEN
                     : l->ending                 ? NBT_ACCESSORY_IO
                     : l->txBusy                 ? NBT_ACCESSORY_BUSY
                     : !size || size > kTxBuffer ? NBT_ACCESSORY_MALFORMED
                                                 : NBT_ACCESSORY_OK;
    if (reason == NBT_ACCESSORY_OK) {
        const Usbdi &u = api(table_);
        memcpy(l->txBuffer, data, size);
        l->txSize = static_cast<uint32_t>(size);
        l->txBusy = true;
        l->txDone = l->zlpSent = false;
        u.setup_bulk(l->txUrb, URB_DIR_OUT, l->txBuffer, l->txSize);
        ++l->outstanding;
        if (u.io(l->txUrb, l->out, &onWrite, l, USBD_TIME_INFINITY)) {
            --l->outstanding;
            l->txBusy = false;
            reason = NBT_ACCESSORY_IO;
        }
    }
    pthread_mutex_unlock(&mutex_);
    return reason;
}

void AccessoryPort::txDone(void *urb, void *opaque) {
    Link &l = *static_cast<Link *>(opaque);
    AccessoryPort &port = *l.port;
    uint32_t status = 0, length = 0;
    api(port.table_).urb_status(static_cast<usbd_urb *>(urb), &status, &length);
    pthread_mutex_lock(&port.mutex_);
    const bool ok = (status & USBD_URB_STATUS_MASK) == USBD_STATUS_CMP;
    if (l.zlpSent) {
        l.zlpOk = ok; // a phone that refuses them gets none after this
        l.txOk = true;
    } else {
        l.txOk = ok;
    }
    l.txDone = true;
    --l.outstanding;
    pthread_cond_broadcast(&port.idle_);
    pthread_mutex_unlock(&port.mutex_);
    port.signal();
}

int AccessoryPort::written(unsigned link) {
    pthread_mutex_lock(&mutex_);
    Link *l = linkOf(link);
    int result = -1;
    if (l && l->txBusy && l->txDone) {
        const Usbdi &u = api(table_);
        const bool zlp =
            l->txOk && !l->zlpSent && l->zlpOk && !l->ending && l->txSize % l->maxPacket == 0;
        if (zlp) {
            l->zlpSent = true;
            l->txDone = false;
            u.setup_bulk(l->txUrb, URB_DIR_OUT, l->txBuffer, 0);
            ++l->outstanding;
            if (u.io(l->txUrb, l->out, &onWrite, l, USBD_TIME_INFINITY)) {
                --l->outstanding;
                l->txDone = true; // the data went out; only the zero-length part did not
                l->zlpOk = false;
            }
        }
        if (l->txDone) {
            result = l->txOk ? NBT_ACCESSORY_OK : NBT_ACCESSORY_IO;
            l->txBusy = false;
        }
    }
    pthread_mutex_unlock(&mutex_);
    return result;
}

} // namespace usb
} // namespace nbt

#endif
