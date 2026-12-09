// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_GAMEPAD_USB_CANDIDATES_HPP
#define NBT_GAMEPAD_USB_CANDIDATES_HPP
#ifdef __QNX__
#include "nbt/gamepad/reports.hpp"
#include "nbt/gamepad/usbdi.hpp"
namespace nbt {
namespace gamepad {
/* What the USB transport keeps of the pads io-usb reports. */
const unsigned kSlots = NBT_GAMEPAD_PADS;
/* A pad that failed to open is retried after 2 s, then 4, 8 ... up to 60 s: on
 * the car a pad failed GET_CONFIGURATION right after a hand-over between the GUI
 * and an application and worked when opened again (2026-11-18). */
const uint64_t kRetryFirstMs = 2000, kRetryMaxMs = 60000;
struct Blocked {
    usbd_device_instance_t instance;
    uint64_t retryAt, delay;
    bool seen;        // reported since the last connect; removals are missed while disconnected
    const char *step; // where the last open stopped (UsbDevice::failure)
};
/* io-usb reuses a port's device number (and generation 0) for the next
 * device plugged there: the vendor and product tell them apart. On the car
 * an Xbox pad was taken for a PS4 pad that had failed there (2026-11-18). */
inline bool same(const usbd_device_instance_t &a, const usbd_device_instance_t &b) {
    return a.path == b.path && a.devno == b.devno && a.generation == b.generation &&
           a.ident.vendor == b.ident.vendor && a.ident.device == b.ident.device;
}
/* A device that may be a supported pad: by its class, as a HID pad, or a
 * composite device of a GIP pad maker. */
inline bool padCandidate(const usbd_device_ident_t &i) {
    if (identify(i.vendor, i.device, i.dclass, i.subclass, i.protocol) != Unsupported ||
        identify(i.vendor, i.device, 3, 0, 0) != Unsupported) {
        return true;
    }
    return (i.dclass == 0 || i.dclass == 0xef) &&
           (i.vendor == 0x045e || i.vendor == 0x0e6f || i.vendor == 0x0f0d || i.vendor == 0x24c6 ||
            i.vendor == 0x20d6 || i.vendor == 0x2dc8);
}
} // namespace gamepad
} // namespace nbt
#endif
#endif
