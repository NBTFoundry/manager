// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_GAMEPAD_USBDI_HPP
#define NBT_GAMEPAD_USBDI_HPP
#include "nbt/usb/usbdi.hpp"
#ifdef __QNX__
namespace nbt {
namespace gamepad {
using usb::Usbdi;
using usb::usbdi;
} // namespace gamepad
} // namespace nbt
#endif
#endif
