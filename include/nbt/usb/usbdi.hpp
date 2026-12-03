// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_USB_USBDI_HPP
#define NBT_USB_USBDI_HPP
/* libusbdi, the head unit's USB host API, as the manager's USB users share it:
 * gamepads (the GUI) and phones in accessory mode (an application's host,
 * capability `accessory`). Desktop builds use tests/fake_usb (NBT_USB_FAKE). */
#if defined(__QNX__) || defined(NBT_USB_FAKE)
#include <sys/usbdi.h>
namespace nbt {
namespace usb {
#define NBT_USBDI_FUNCTIONS(X)                                                                     \
    X(connect)                                                                                     \
    X(disconnect)                                                                                  \
    X(attach)                                                                                      \
    X(detach)                                                                                      \
    X(device_descriptor)                                                                           \
    X(interface_descriptor)                                                                        \
    X(endpoint_descriptor)                                                                         \
    X(parse_descriptors)                                                                           \
    X(select_config)                                                                               \
    X(select_interface)                                                                            \
    X(open_pipe)                                                                                   \
    X(close_pipe)                                                                                  \
    X(abort_pipe)                                                                                  \
    X(alloc)                                                                                       \
    X(free)                                                                                        \
    X(alloc_urb)                                                                                   \
    X(free_urb)                                                                                    \
    X(setup_interrupt)                                                                             \
    X(setup_vendor)                                                                                \
    X(setup_bulk)                                                                                  \
    X(io)                                                                                          \
    X(urb_status)                                                                                  \
    X(reset_device)
/* The libusbdi entry points, all from one library. */
struct Usbdi {
#define NBT_USBDI_MEMBER(name) decltype(&::usbd_##name) name;
    NBT_USBDI_FUNCTIONS(NBT_USBDI_MEMBER)
#undef NBT_USBDI_MEMBER
};
/* The car's /lib/libusbdi.so.2 (NBT-AAD's, proven on the car) when it loads
 * with every entry point; otherwise the SDK copy linked in. Chosen once per
 * process and logged; never mixed, since each library keeps its own pools.
 * Under NBT_TESTING, NBT_TEST_USBDI_LIBRARY names a library to use instead.
 * NULL: none (a desktop build without one). */
const Usbdi *table();
#ifdef __QNX__
/* table(), which a QNX build always has. */
const Usbdi &usbdi();
#endif
} // namespace usb
} // namespace nbt
#endif
#endif
