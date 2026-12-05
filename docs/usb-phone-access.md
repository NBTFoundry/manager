<!-- SPDX-License-Identifier: MPL-2.0 -->
# USB phone access

In App Manager open Settings → Pairing → Add Phone → USB. Connect a data cable,
unlock the Android phone, open NBT Manager and choose Pair via USB. Allow the
Android accessory prompt; answer Yes on the car to pair that phone. USB pairing
uses no QR or comparison digits. Installation and removal keep their car-side
approvals. Wi-Fi remains a separate choice in Add Phone.

Each saved phone-app car keeps its selected USB/Wi-Fi method. USB cars prompt for
the cable and never join Wi-Fi or fall back to it. One phone can retain both kinds
of car. To change a method, explicitly pair that method as a new record; existing
records and keys are retained. The head unit remembers USB enabled locally and
tries to acquire its lease when App Manager opens again. Release USB on the Add
Phone menu disables it and frees the accessory owner. USB access runs only while
App Manager is open and the phone app is in the foreground. USB does not install
Manager on a bare head unit; use the existing installer for that first step.

The car shows unlock/open-app/reconnect guidance while waiting. A silent phone
cannot reveal its lock state conclusively. The initial wait is five minutes;
local approval gets its own 60 seconds after the proposal arrives. Detach removes
an unapproved proposal while preserving the initial wait. Unlock without detach
can resume; detach/reconnect may require retrying Pair via USB on the phone.
A foreground heartbeat detects a silent/background app within ten seconds; a
returning native app re-handshakes even if USB never re-enumerated.
After an uncertain transfer, refresh status before retrying a mutation. Approved
installation work runs on the car independently of the phone connection.

Wired Android Auto and Manager USB have one cooperating cross-process lease.
Stop the active accessory app explicitly or release Manager USB before starting
the other. An app's host refuses startup if it cannot prepare its declared
accessory channel. A phone already in an earlier AOA identity needs unplug/replug;
Manager does not reset or take over that identity. Old accessory hosts predating
the lease must be stopped before using this candidate.

Implementation: `PhoneChannel` carries bounded framed HTTP over an established
stream, independent of dial/accept direction; `PhoneUsb` adapts QNX AOA. WebServer
supplies each logical request's immutable target/transport context to the shared
phone API. `UsbAccessoryLink`, `UsbWire` and `UsbHttp` adapt Android consent, native
buffering and streams. `car/transport.ts` owns per-car method selection and shared
operation lifetime. Signing and all feature operations share existing sessions.
Apple usbmux remains design-only; no Apple library, listener or capability is added.
See [the wire contract](../PROTOCOL.md#usb-phone-transport-1), [design](usb-phone-plan.md)
and [Android research](usb-phone-android-research.md).

Host contract tests exercise real framing, HTTP, cryptography and local approvals;
phone tests cover mixed records, strict cable selection and native stream framing.
These checks and cross-builds do not establish physical compatibility. Before
release, test an antenna-less head unit and Android 10/API 36+ phones from two OEM
families: debugging off, locked attach/unlock, consent denial, wrong car, app
backgrounding, unplug before approval/during upload/after approval, large files
and logs, manager update/reopen, retained identity/keys, sticks/gamepads and wired
Android Auto handoff. Record head-unit firmware, phone model/version, port/cable,
re-enumeration, OEM driver restoration and observed throughput. A new signed
Android store build is required; JavaScript-only updates cannot add this transport.
