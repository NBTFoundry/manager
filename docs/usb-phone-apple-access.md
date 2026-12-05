<!-- SPDX-License-Identifier: MPL-2.0 -->
# iPhone over USB

For head units without Wi-Fi. Beta: built from Apple's USB multiplexing as
[researched](usb-phone-apple-research.md), checked against a fake USB stack and
the phone app's own code, not yet on an iPhone in a car.

## For the driver

1. App Manager: **Settings → Pairing → Add Phone → USB**.
2. Plug the iPhone in with a data cable, unlock it, allow the accessory if iOS asks.
3. Phone app, in the foreground: **Pair via USB**. Answer **Yes** on the car.

From then on the saved car uses the cable for everything and never tries Wi-Fi.
The phone app must be open and the iPhone unlocked; iOS closes the link when
the app goes to the background.

While App Manager uses the iPhone, iDrive's own iPod connection to it (music
over USB) is off: unplug and replug the phone to give it back. Use Wi-Fi
CarPlay, not wired, with it.

## How it works

- The phone app listens on loopback TCP port 17651 while a cable action runs
  (`UsbListener`); no LAN socket, no Bonjour, no private entitlement.
- The car connects to that port through the mux interface (`ff/fe/02`):
  `usb::AppleMux`, version negotiation, v2 setup, one TCP-like stream, one
  unacknowledged 4 KiB segment at a time, 64 KiB windows.
- `PhoneUsb` offers the stream to `PhoneChannel`: the same HELLO, signed
  requests and car-side approvals as Android. No Apple trust record is read or
  written, no lockdown service started.

## What the car does to an iPhone, and when

- Nothing until the driver asks: Apple devices are listed and opened only while
  Add Phone → USB shows, then for good once an iPhone running the phone app
  answered (`state/manager/phone-usb-apple`; cleared with the last phone).
- iDrive's iPod driver selects a configuration without the mux interface.
  Opening selects the lowest configuration that has it, at most three times per
  plugging in (iDrive may select its own back), then leaves the phone alone.
- Never: a device reset, an Apple control request, stopping iDrive's drivers.
- The phone app closed or in the background: the connection is refused and
  asked again every 2 s on the same link. No answer at all for 10 s, or two
  minutes without traffic, closes the link; discovery starts over.

## Reading a car test

Debug log, lines `accessory: USB`:

| Line | Means |
| --- | --- |
| `05ac:… plugged in` | io-usb reported the iPhone |
| `configuration N of M selected for its mux interface (was K, try T): ok` | the mux configuration was selected; `was K` is iDrive's choice |
| `no mux interface in its M configurations` | this iPhone or iOS offers none: send the log |
| `configuration N did not hold` | iDrive selected its own back three times: USB for this phone needs iDrive's iPod driver out of the way, not done |
| `open as link 0` | the bulk pair is open; the phone app's HELLO follows when it is in the foreground |
| `no bulk in/out pair` | the pipes could not be opened (another driver holds them) |

Still to learn from hardware: whether the app port answers before the iPhone
trusts the car, Lightning and USB-C alike, and what iDrive's iPod driver does
after the configuration change.
