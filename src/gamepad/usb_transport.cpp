// SPDX-License-Identifier: MPL-2.0
#include "nbt/gamepad/transport.hpp"
#include <new>
#ifdef __QNX__
#include "nbt/gamepad/usb_candidates.hpp"
#include "nbt/gamepad/usb_device.hpp"
#include "nbt/gamepad/usb_discovery.hpp"
#include "nbt/log.h"
#include "nbt/util.h"
#include <errno.h>
#include <string.h>
#include <sys/stat.h>
namespace nbt {
namespace gamepad {
namespace {
class QnxUsb;
QnxUsb *callbackOwner = NULL; // initialized before connect, cleared after disconnect
class QnxUsb : public UsbTransport {
public:
    QnxUsb()
        : mutex_(), connection_(NULL), devices_(), candidates_(), active_(), count_(0), attached_(),
          removed_(), blocked_(), blockedCount_(0), lastError_(0), connectedAt_(0) {
    }
    ~QnxUsb() {
        stop();
    }
    bool start() override {
        if (connection_ || callbackOwner) {
            return false;
        }
        usbd_connect_parm_t p;
        memset(&p, 0, sizeof(p));
        memset(&ids_, 0xff, sizeof(ids_));
        funcs_.nentries = _USBDI_NFUNCS;
        funcs_.insertion = &insert;
        funcs_.removal = &remove;
        funcs_.event = NULL;
        p.path = NULL; // libusbdi's default, as NBT-AAD uses on the car
        p.vusb = USB_VERSION;
        p.vusbd = USBD_VERSION;
        p.ident = &ids_;
        p.funcs = &funcs_;
        p.connect_wait = 1;
        {
            core::LockGuard lock(mutex_);
            for (unsigned n = 0; n < blockedCount_; ++n) {
                blocked_[n].seen = false;
            }
        }
        callbackOwner = this;
        const int connected = usbdi().connect(&p, &connection_);
        if (connected) {
            if (connected != lastError_) { // retried every 500 ms: log each new cause once
                nbt_logf("gamepad: usbd_connect failed (%d)", connected);
                lastError_ = connected;
            }
            connection_ = NULL;
            callbackOwner = NULL;
            return false;
        }
        lastError_ = 0;
        (void)nbt_monotonic_ms(&connectedAt_);
        return true;
    }
    void stop() override {
        for (unsigned slot = 0; slot < kSlots; ++slot) {
            devices_[slot].cancel();
            devices_[slot].clear(); // libusbdi destroys its allocator on the last disconnect
        }
        if (connection_) {
            NBT_CHECK(usbdi().disconnect(connection_) == 0);
            connection_ = NULL;
        }
        if (callbackOwner == this) {
            callbackOwner = NULL;
        }
        core::LockGuard lock(mutex_);
        count_ = 0;
        for (unsigned slot = 0; slot < kSlots; ++slot) {
            attached_[slot] = removed_[slot] = false;
        }
    }
    int poll(unsigned slot, uint8_t out[64], size_t &size) override {
        if (!connection_ || slot >= kSlots) {
            return -1;
        }
        uint64_t now = 0;
        (void)nbt_monotonic_ms(&now);
        UsbDevice &device = devices_[slot];
        usbd_device_instance_t instance;
        bool removed;
        {
            core::LockGuard lock(mutex_);
            if (!attached_[slot]) {
                if (count_) {
                    active_[slot] = candidates_[--count_];
                    attached_[slot] = true;
                } else if (!retryDue(slot, now)) {
                    return 0;
                }
            }
            removed = removed_[slot];
            instance = active_[slot];
        }
        if (removed) { // closed alone: the other slots' pads stay open
            release(slot, NULL, now);
            return -1;
        }
        if (device.family() == Unsupported) {
            if (!device.open(connection_, instance)) {
                release(slot, device.failure() ? device.failure() : "open failed", now);
                return -1;
            }
            core::LockGuard lock(mutex_);
            if (Blocked *b = blockedEntry(instance)) {
                *b = blocked_[--blockedCount_];
            }
        }
        const int result = device.poll(out, size);
        if (result < 0) {
            release(slot, "read ended", now);
        }
        return result;
    }
    bool write(unsigned slot, const uint8_t *p, size_t n) override {
        return slot < kSlots && devices_[slot].write(p, n);
    }
    void close(unsigned slot) override {
        if (slot >= kSlots) {
            return;
        }
        uint64_t now = 0;
        (void)nbt_monotonic_ms(&now);
        release(slot, "write failed", now);
    }
    Family family(unsigned slot) const override {
        return slot < kSlots ? devices_[slot].family() : Unsupported;
    }
    unsigned vendor(unsigned slot) const override {
        return slot < kSlots ? devices_[slot].vendor() : 0;
    }
    unsigned product(unsigned slot) const override {
        return slot < kSlots ? devices_[slot].product() : 0;
    }
    UsbProblem problem() const override {
        core::LockGuard lock(mutex_);
        UsbProblem p = {lastError_, 0, 0, NULL};
        if (blockedCount_) { // a pad still plugged in that could not be opened
            const Blocked &b = blocked_[blockedCount_ - 1];
            p.vendor = b.instance.ident.vendor;
            p.product = b.instance.ident.device;
            p.step = b.step;
        }
        return p;
    }

private:
    /* The slot's pad closed: transfers drained, detached, buffers freed; the
     * connection stays for the other slots. With `step`, a pad still plugged
     * in is opened again later; decided under the lock the removal callback
     * takes, so a pad removed meanwhile is never retried. */
    void release(unsigned slot, const char *step, uint64_t now) {
        devices_[slot].cancel();
        devices_[slot].clear();
        core::LockGuard lock(mutex_);
        if (step && attached_[slot] && !removed_[slot]) {
            block(blockedEntry(active_[slot]), active_[slot], step, now);
        }
        attached_[slot] = removed_[slot] = false;
    }
    /* Called with the lock held: a pad open, or being opened, in a slot. */
    bool inUse(const usbd_device_instance_t &i) const {
        for (unsigned slot = 0; slot < kSlots; ++slot) {
            if (attached_[slot] && same(active_[slot], i)) {
                return true;
            }
        }
        return false;
    }
    Blocked *blockedEntry(const usbd_device_instance_t &i) {
        for (unsigned n = 0; n < blockedCount_; ++n) {
            if (same(blocked_[n].instance, i)) {
                return &blocked_[n];
            }
        }
        return NULL;
    }
    /* Called with the lock held after a failed open or read: tried again
     * after 2 s, doubling up to 60 s. */
    void block(Blocked *b, const usbd_device_instance_t &instance, const char *step, uint64_t now) {
        if (!b) {
            if (blockedCount_ == 8) {
                memmove(blocked_, blocked_ + 1, 7 * sizeof(blocked_[0]));
                --blockedCount_;
            }
            b = &blocked_[blockedCount_++];
            b->instance = instance;
            b->delay = kRetryFirstMs;
        } else {
            b->delay = b->delay * 2 > kRetryMaxMs ? kRetryMaxMs : b->delay * 2;
        }
        b->seen = true;
        b->retryAt = now + b->delay;
        b->step = step;
        nbt_logf("gamepad: USB %04x:%04x (dev=%u gen=%u): %s; next try in %u s",
                 static_cast<unsigned>(instance.ident.vendor),
                 static_cast<unsigned>(instance.ident.device),
                 static_cast<unsigned>(instance.devno), static_cast<unsigned>(instance.generation),
                 step, static_cast<unsigned>(b->delay / 1000));
    }
    /* Called with the lock held while the slot is free: forgets pads not
     * reported since connecting (unplugged meanwhile) and picks one whose
     * retry is due, and that no other slot holds, for the slot. */
    bool retryDue(unsigned slot, uint64_t now) {
        for (unsigned n = 0; n < blockedCount_;) {
            if (!blocked_[n].seen && now >= connectedAt_ + 1000) {
                blocked_[n] = blocked_[--blockedCount_];
            } else {
                ++n;
            }
        }
        for (unsigned n = 0; n < blockedCount_; ++n) {
            if (blocked_[n].seen && now >= blocked_[n].retryAt && !inUse(blocked_[n].instance)) {
                active_[slot] = blocked_[n].instance;
                attached_[slot] = true;
                return true;
            }
        }
        return false;
    }
    static void insert(usbd_connection *, usbd_device_instance_t *i) {
        QnxUsb *s = callbackOwner;
        if (i) { // every device io-usb reports, gamepad or not: the car's evidence
            nbt_logf("gamepad: USB device %04x:%04x class %02x/%02x/%02x",
                     static_cast<unsigned>(i->ident.vendor), static_cast<unsigned>(i->ident.device),
                     static_cast<unsigned>(i->ident.dclass),
                     static_cast<unsigned>(i->ident.subclass),
                     static_cast<unsigned>(i->ident.protocol));
        }
        if (!s || !i || !padCandidate(i->ident)) {
            return;
        }
        core::LockGuard lock(s->mutex_);
        if (Blocked *b = s->blockedEntry(*i)) {
            b->seen = true; // still there: retried on its own schedule
            return;
        }
        if (s->inUse(*i)) { // reported again (an interface of a composite pad)
            return;
        }
        for (unsigned n = 0; n < s->count_; ++n) {
            if (same(s->candidates_[n], *i)) {
                return;
            }
        }
        if (s->count_ < 8) {
            // Pop from the end, maintaining first-in selection.
            memmove(s->candidates_ + 1, s->candidates_, s->count_ * sizeof(*i));
            s->candidates_[0] = *i;
            ++s->count_;
        }
    }
    static void remove(usbd_connection *, usbd_device_instance_t *i) {
        QnxUsb *s = callbackOwner;
        if (!s || !i) {
            return;
        }
        core::LockGuard lock(s->mutex_);
        for (unsigned n = 0; n < s->blockedCount_;) {
            if (same(s->blocked_[n].instance, *i)) {
                s->blocked_[n] = s->blocked_[--s->blockedCount_];
            } else {
                ++n;
            }
        }
        for (unsigned slot = 0; slot < kSlots; ++slot) {
            if (s->attached_[slot] && same(s->active_[slot], *i)) {
                s->removed_[slot] = true;
                nbt_logf("gamepad: USB %04x:%04x removed (pad %u)",
                         static_cast<unsigned>(i->ident.vendor),
                         static_cast<unsigned>(i->ident.device), slot + 1);
            }
        }
        for (unsigned n = 0; n < s->count_;) {
            if (same(s->candidates_[n], *i)) {
                s->candidates_[n] = s->candidates_[--s->count_];
            } else {
                ++n;
            }
        }
    }
    mutable core::Mutex mutex_;
    usbd_connection *connection_;
    UsbDevice devices_[kSlots];
    usbd_device_instance_t candidates_[8], active_[kSlots];
    unsigned count_;
    bool attached_[kSlots], removed_[kSlots];
    usbd_funcs_t funcs_;
    usbd_device_ident_t ids_;
    Blocked blocked_[8];
    unsigned blockedCount_;
    int lastError_;
    uint64_t connectedAt_;
};
} // namespace
std::unique_ptr<UsbTransport> makeUsbTransport() {
    return std::unique_ptr<UsbTransport>(new (std::nothrow) QnxUsb());
}
} // namespace gamepad
} // namespace nbt
#else
namespace nbt {
namespace gamepad {
std::unique_ptr<UsbTransport> makeUsbTransport() {
    return std::unique_ptr<UsbTransport>();
}
} // namespace gamepad
} // namespace nbt
#endif
