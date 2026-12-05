<!-- SPDX-License-Identifier: MPL-2.0 -->
# iPhone USB candidate

The iPhone app now accepts an established USB mux stream on loopback port 17651.
In App Manager choose Settings → Pairing → Add Phone → USB, unplug/replug a data
cable with Manager already open, unlock the iPhone, keep NBT Manager in the
foreground and choose Pair via USB. Answer Yes on the car. A saved car's Connection
choice controls every later operation; USB never attempts Wi-Fi. USB uses the
existing phone key, request signatures and car-side approvals without a QR code
or comparison digits.

Allow the phone's system accessory prompt if shown. Apple host trust is separate
from Manager approval. This adapter does not invoke lockdown or manage Apple trust
records. A blocked or silent phone cannot be diagnosed as locked from USB alone;
the car's existing unlock/open/reconnect instructions remain appropriate. If the
phone is locked, backgrounded or force-quit, unlock/open it, reconnect and retry.
After an interrupted mutation refresh status before retrying it.

## Implementation boundary

`usb::AppleMux` implements bounded version negotiation, v2 setup and a single
flow-controlled app-port connection over the reliable USB bulk pair. It emits
one mux packet per bulk transfer and parses fragmented/coalesced input with a
64 KiB limit. One outbound TCP segment is unacknowledged at a time; receive
window, sequence, ACK, port and payload bounds are checked. Connection refusal,
malformation and handshake timeout close the stream and retry discovery. Releasing
USB sends a bounded best-effort app-stream RST before closing the bulk pipes.

`AccessoryPort` exposes Apple devices only to Manager's phone mode and opens
only ff/fe/02 in the current configuration. Other accessory clients retain AOA
behavior. `PhoneUsb` offers the resulting byte stream to `PhoneChannel`; it owns
no phone key, HTTP route or approval. No GPL usbmuxd implementation is embedded.
The wire facts are referenced in [the research](usb-phone-apple-research.md).

On iOS `UsbListener` owns loopback sockets and foreground/protected-data lifetime;
`UsbWire` owns bounded frames, credits and heartbeat; `UsbHttp` shares `HttpWire`
and streamed files. `RequestText` binds the USB signing domain to the car identity.
The listener exposes neither a LAN endpoint nor Bonjour discovery. Older native
builds still omit USB capability. No private entitlement, developer tunnel or
Apple service-launch path is added.

## Acceptance before claiming hardware support

Host tests and QNX compilation do not demonstrate stock-iPhone reachability.
Run this matrix on a bench, record firmware, app build, phone/iOS, connector,
port/cable, USB descriptors, ownership and throughput:

1. Install a distribution/TestFlight build on stock USB-C and Lightning iPhones,
   Developer Mode off, no Xcode, jailbreak or development tunnel. Disable Wi-Fi
   and cellular networking; verify this exact loopback app port through USB mux.
   First isolate listener feasibility with a desktop usbmux host, then use QNX.
2. Test never-trusted/trusted hosts, denied/revoked trust and system accessory
   restrictions. Record which permissions the app port actually requires. If
   lockdown trust is required, this candidate must report failure; it cannot
   manufacture trust or borrow OEM/desktop pairing records.
3. Test locked attach, first unlock after reboot, relock, foreground/background,
   cancellation, force-quit, reconnect and a different saved car. Confirm No/Yes
   stays on the car and no Wi-Fi permission/join occurs for USB cars.
4. Exercise inventory, settings, large upload/download/log/icon transfers,
   refusal, detach before/during/after local approval and Manager restart/update.
   Retain car identity and phone key, and verify per-car switching uses that key.
5. With QNX in the current USB configuration, establish that opening the mux bulk
   pair excludes other consumers. Check USB sticks/gamepads and OEM restoration.
   Stop wired CarPlay first. Concurrent CarPlay/iAP2 is unproven; there is no
   Apple driver takeover or configuration-switch fallback.
6. Validate the App Store distribution/review path separately. A successful
   development or TestFlight session is not an App Store compatibility guarantee.

If a device exposes no usable mux interface, unlock, keep the app open and
reconnect. If it remains unavailable, preserve the current configuration and
collect descriptor/ownership evidence on the bench. Do not reset the phone or
kill OEM services as a workaround.
