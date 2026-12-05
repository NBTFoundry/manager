// SPDX-License-Identifier: MPL-2.0
// AccessoryPort's parts, shared by its files (accessory_port.cpp: devices;
// accessory_switch.cpp: the AOA switch; accessory_link.cpp and
// accessory_transfer.cpp: links; driver_claim.cpp: iDrive's driver).
#ifndef NBT_USB_ACCESSORY_INTERNAL_HPP
#define NBT_USB_ACCESSORY_INTERNAL_HPP

#include "nbt/usb/accessory_port.hpp"
#include "nbt/usb/usbdi.hpp"

namespace nbt {
namespace usb {

const unsigned kDevicesMax = 16;
const unsigned kRxSlots = 8;      // bulk-in transfers kept queued in io-usb
const uint32_t kRxBuffer = 16384; // as iDrive's accessory driver reads (-l 16384)
const uint32_t kTxBuffer = NBT_ACCESSORY_BODY_MAX;
const uint64_t kDriverGraceMs = 2000; // iDrive starts its driver meanwhile, then it is stopped

struct AccessoryPort::Device {
    bool used, accessory, presentAtStart, done;
    usbd_device_instance_t instance;
    char key[NBT_ACCESSORY_KEY_MAX + 1];
    uint64_t pluggedMs, nextTryMs;
    int last;                      // the last switch attempt's result, to log changes only
    uint8_t muxConfig, muxSelects; // Apple: the configuration we selected, how often
};

struct AccessoryPort::Slot {
    AccessoryPort *port;
    unsigned link;
    usbd_urb *urb;
    uint8_t *buffer;
    uint32_t sequence, length;
    bool busy, done, ok;
};

struct AccessoryPort::Link {
    AccessoryPort *port;
    unsigned index;
    bool used, receiving, ending, told;
    char key[NBT_ACCESSORY_KEY_MAX + 1];
    usbd_device *device;
    usbd_pipe *in, *out;
    unsigned maxPacket, outstanding;
    Slot slots[kRxSlots];
    uint32_t nextSubmit, nextDeliver;
    uint8_t reason;
    char why[96];
    usbd_urb *txUrb;
    uint8_t *txBuffer;
    uint32_t txSize;
    bool txBusy, txDone, txOk, zlpSent, zlpOk;
};

inline const Usbdi &api(const void *table) {
    return *static_cast<const Usbdi *>(table);
}

uint64_t nowMs();
bool isAccessory(const usbd_device_instance_t &instance);

/* driver_claim.cpp: iDrive's accessory driver (devc-serusb-aoap). */
AccessoryPort::Claim *claimDriver(const char *app);
void releaseDriver(AccessoryPort::Claim *claim);
/* Its processes: how many run; each gets SIGTERM, then SIGKILL 2 s later. */
int stopDrivers(const char *app, long signalled[4], uint64_t termAt[4]);

} // namespace usb
} // namespace nbt

#endif
