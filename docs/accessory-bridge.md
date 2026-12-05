<!-- SPDX-License-Identifier: MPL-2.0 -->
# Phones on USB (capability `accessory`, bridge 1.19)

An application talks to an Android phone on the head unit's USB in Android
Open Accessory (AOA) mode through its host: the host switches phones with the
application's identity and opens each accessory's bulk pair as a link. The
application never sees other USB devices. Built for Android Auto over USB,
open to any application.

## Declaration

`--bridge 1.19 --bridge-optional accessory` (or `--bridge-uses`). No policy.
Shown to the driver as "phone network" ([permissions.md](permissions.md)).

One process holds the head unit's USB at a time. App Manager's own phone link
([usb-phone-access.md](usb-phone-access.md)) hands it over at every start of an
application that declares `accessory`. When USB still cannot be had (another
accessory application runs):

- optional: the application starts without the channel (no `NBT_ACCESSORY_FD`);
- required (`--bridge-uses`): the start is refused.

## Channel

`NBT_ACCESSORY_FD=16`: a stream (`include/nbt/accessory_wire.h`, the SDK's
`nbt::app::Accessory`). Each frame: 4-byte big-endian size, then version 1,
kind, link, argument, 4-byte big-endian value, body (at most 64 KiB).

| Application | Host's answer |
| --- | --- |
| `01` HELLO: value, session; six NUL-ended strings (manufacturer, model, description, version, URI, serial; 127 printable characters each) | `81` READY: reason, value: the session, one byte of flags (bit 0: iDrive's driver path claimed). Then `89` for each accessory |
| `02` SWITCH: value, ms plugged in at least | `82` SWITCHED: value, how many |
| `03` OPEN: link 0-3, body: key | `83` OPENED: reason |
| `04` RECEIVE: link | `8b` DATA: sequence, bytes, in order |
| `05` WRITE: link, bytes | `85` WRITTEN: reason |
| `06` ABORT: link | `8c` ENDED: reason, why |
| `07` CLOSE: link | `87` CLOSED |
| `08` RESET: key | `88` RESET_DONE: reason, key |
| | `89` PLUGGED: key, value vendor << 16 \| product, argument bit 0: in accessory mode before HELLO; `8a` UNPLUGGED: key |

Reasons: 0 OK, 1 UNAVAILABLE (no USB host), 2 MALFORMED, 3 NO_DEVICE,
4 BUSY, 5 IO, 6 NOT_OPEN, 7 NO_HELLO.

Sessions: another HELLO starts over on the same stream (a process restarted
with the descriptor): the earlier session's links close, the accessories are
told again, all as present at start (a session of the earlier process may
still run on them). The application skips what comes before its READY: the
stream may hold the rest of a frame the earlier process had begun reading.

## Host

- HELLO connects to io-usb (`nbt::usb::AccessoryPort`, libusbdi through
  `nbt::usb::table()`, shared with the gamepads).
- iDrive's accessory driver (`devc-serusb-aoap`) must not read the phone
  alongside: its path is claimed (opens refused) while the application runs;
  where that does not take, running drivers are stopped (TERM, KILL after
  2 s) and an accessory is offered 2 s after it appears, once none runs.
- SWITCH asks each device plugged in long enough (never hubs, HID, audio,
  video, printers, mass storage, Apple or the head unit's own Microchip
  devices) for its AOA protocol, sends the identity and starts accessory
  mode; a device that does not answer is asked again each second for 2 min,
  one that times out never again.
- A link: the accessory's first bulk in/out pair (not adb's), 8 reads of
  16 KiB queued; a read is passed on before it is queued again, so a slow
  application slows the phone instead of losing data. One write at a time,
  a zero-length transfer after a multiple of the packet size.
- Keys: `usb<path>.<device>.<generation>`; a reset or replug gives a new one.
- The links close and the driver comes back when the application ends.

## Tests

`tests/test_app_host.py` (`accessory`) with `tests/fake_usbdi.cpp`;
`tests/test_bridge.cpp`; fuzz target `accessory-wire`.
