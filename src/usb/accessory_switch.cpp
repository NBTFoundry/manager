// SPDX-License-Identifier: MPL-2.0
// AccessoryPort: the switch of a phone to Android Open Accessory mode, and the
// USB reset of an accessory.
#include "nbt/usb/accessory_port.hpp"

#if defined(__QNX__) || defined(NBT_USB_FAKE)
#include "accessory_internal.hpp"

#include "nbt/log.h"

#include <errno.h>
#include <string.h>

namespace nbt {
namespace usb {

namespace {

const uint16_t kApple = 0x05ac;     // CarPlay's: never asked
const uint16_t kMicrochip = 0x0424; // the head unit's own hub and network adapter
const uint64_t kRetryMs = 1000, kGiveUpMs = 120000;
const uint32_t kControlTimeoutMs = 1000;
const uint32_t kControlBuffer = 256;
// The Android Open Accessory requests.
const uint16_t kGetProtocol = 51, kSendString = 52, kStart = 53;

/* Classes that are never a phone; some USB sticks misbehave on the AOA
 * request. */
bool neverPhone(const usbd_device_instance_t &i) {
    switch (i.ident.dclass) {
    case 0x01: // audio
    case 0x03: // HID (gamepads included)
    case 0x07: // printer
    case 0x08: // mass storage
    case 0x09: // hub
    case 0x0e: // video
        return true;
    default:
        return i.ident.vendor == kApple || i.ident.vendor == kMicrochip;
    }
}

enum Switch { kSent, kNoAoa, kFailed, kTimedOut };

struct Control {
    const Usbdi &u;
    usbd_device *device;
    usbd_pipe *pipe;
    usbd_urb *urb;
    uint8_t *buffer;
    uint32_t moved;
};

/* One vendor request, waited for inside usbd_io (io-usb times it out and
 * takes the URB back; a completion callback never came on the car). */
Switch request(Control &c, bool in, uint16_t request, uint16_t index, const char *data, size_t n) {
    if (!in && n) {
        memcpy(c.buffer, data, n);
    }
    c.u.setup_vendor(c.urb,
                     in  ? (URB_DIR_IN | URB_SHORT_XFER_OK)
                     : n ? URB_DIR_OUT
                         : URB_DIR_NONE,
                     request,
                     USB_TYPE_VENDOR | USB_RECIPIENT_DEVICE |
                         (in ? USB_DIRECTION_HOST : USB_DIRECTION_DEVICE),
                     0, index, n ? c.buffer : NULL, static_cast<uint32_t>(n));
    const int r = c.u.io(c.urb, c.pipe, NULL, NULL, kControlTimeoutMs);
    uint32_t status = 0;
    c.moved = 0;
    c.u.urb_status(c.urb, &status, &c.moved);
    if (r == 0 && (status & USBD_URB_STATUS_MASK) == USBD_STATUS_CMP) {
        return kSent;
    }
    return r == ETIMEDOUT || (status & USBD_URB_STATUS_MASK) == USBD_STATUS_TIMEOUT ? kTimedOut
                                                                                    : kNoAoa;
}

/* Asks for the AOA protocol, sends the identity, starts accessory mode: the
 * phone drops off the bus and comes back as 18d1:2d0x. */
Switch aoaSwitch(const Usbdi &u, usbd_connection *connection, usbd_device_instance_t instance,
                 const char *const *fields, int &protocol) {
    Control c = {u, NULL, NULL, NULL, NULL, 0};
    Switch result = kFailed;
    usbd_desc_node *node = NULL;
    usbd_descriptors_t *d = NULL;
    if (u.attach(connection, &instance, 0, &c.device) == 0 &&
        (d = u.parse_descriptors(c.device, NULL, USB_DESC_DEVICE, 0, &node)) != NULL &&
        u.open_pipe(c.device, d, &c.pipe) == 0 && (c.urb = u.alloc_urb(NULL)) != NULL &&
        (c.buffer = static_cast<uint8_t *>(u.alloc(kControlBuffer))) != NULL) {
        result = request(c, true, kGetProtocol, 0, NULL, 2);
        if (result == kSent && (c.moved < 2 || !(protocol = c.buffer[0] | c.buffer[1] << 8))) {
            result = kNoAoa;
        }
        for (uint16_t i = 0; result == kSent && i < NBT_ACCESSORY_FIELDS; ++i) {
            result = request(c, false, kSendString, i, fields[i], strlen(fields[i]) + 1);
        }
        if (result == kSent) {
            result = request(c, false, kStart, 0, NULL, 0);
        }
    }
    if (c.urb) {
        u.free_urb(c.urb);
    }
    if (c.buffer) {
        u.free(c.buffer);
    }
    if (c.pipe) {
        u.close_pipe(c.pipe);
    }
    if (c.device) {
        u.detach(c.device);
    }
    return result;
}

} // namespace

unsigned AccessoryPort::switchPhones(const char *const *fields, uint32_t minAgeMs) {
    unsigned switched = 0;
    for (unsigned n = 0; n < kDevicesMax; ++n) {
        pthread_mutex_lock(&mutex_);
        Device d = devices_[n];
        const uint64_t now = nowMs();
        const bool due = connection_ && d.used && !d.accessory && !d.done &&
                         !neverPhone(d.instance) && now >= d.pluggedMs + minAgeMs &&
                         now >= d.nextTryMs;
        void *connection = connection_;
        switchSent_ = switchSent_ || due;
        pthread_mutex_unlock(&mutex_);
        if (!due) {
            continue;
        }
        int protocol = 0;
        const Switch r = aoaSwitch(api(table_), static_cast<usbd_connection *>(connection),
                                   d.instance, fields, protocol);
        pthread_mutex_lock(&mutex_);
        Device *now2 = device(d.key);
        if (now2) {
            if (r != now2->last) {
                static const char *const kSaid[] = {"switched to accessory mode",
                                                    "no AOA answer yet", "could not be asked",
                                                    "did not answer"};
                nbt_logf("host %s: accessory: USB %s: %s (AOA protocol %d)", app_, d.key, kSaid[r],
                         protocol);
                now2->last = r;
            }
            // A phone answers or refuses at once: a silent device is no phone.
            now2->done = r == kSent || r == kTimedOut || nowMs() >= d.pluggedMs + kGiveUpMs;
            now2->nextTryMs = nowMs() + kRetryMs;
        }
        pthread_mutex_unlock(&mutex_);
        switched += r == kSent;
    }
    return switched;
}

uint8_t AccessoryPort::reset(const char *key) {
    pthread_mutex_lock(&mutex_);
    Device *d = device(key);
    bool open = false;
    for (unsigned l = 0; l < NBT_ACCESSORY_LINKS; ++l) {
        open = open || (links_[l].used && !strcmp(links_[l].key, key));
    }
    usbd_device_instance_t instance;
    if (d) {
        instance = d->instance;
    }
    const bool accessory = d && d->accessory;
    void *connection = connection_;
    pthread_mutex_unlock(&mutex_);
    if (!accessory || !connection) {
        return NBT_ACCESSORY_NO_DEVICE;
    }
    if (open) {
        return NBT_ACCESSORY_BUSY;
    }
    const Usbdi &u = api(table_);
    usbd_device *device = NULL;
    int r = u.attach(static_cast<usbd_connection *>(connection), &instance, 0, &device);
    if (r == 0) {
        r = u.reset_device(device);
        u.detach(device);
    }
    nbt_logf("host %s: accessory: USB %s reset%s (%d)", app_, key, r ? " failed" : "", r);
    return r ? NBT_ACCESSORY_IO : NBT_ACCESSORY_OK;
}

} // namespace usb
} // namespace nbt

#endif
