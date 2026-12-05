<!-- SPDX-License-Identifier: MPL-2.0 -->
# USB phone access

In App Manager open Settings → Pairing → Add Phone → USB. Connect a data cable,
unlock the phone, open NBT Manager and choose Pair via USB. Allow any system
USB prompt; answer Yes on the car to pair that phone. USB pairing
uses no QR or comparison digits. Installation and removal keep their car-side
approvals. Wi-Fi remains a separate choice in Add Phone.

App Manager listens for paired phones over both Wi-Fi and USB whenever the
interfaces and accessory ownership are available. Choosing a pairing method
opens that method's approval window; it does not turn off the other listener.
USB starts whenever App Manager opens, and retries a temporarily busy owner.
Release USB frees the accessory owner for this opening; Add Phone → USB or
reopening App Manager enables it again. Wi-Fi can be absent or not ready without
blocking USB; missing interfaces are retried, rather than treated as proof of a
missing module or antenna.

On the phone, Your cars → Manage → Connection chooses USB or Wi-Fi for that saved
car. The first switch to Wi-Fi scans the car's Wi-Fi code; the first switch to USB
reads the connected Manager's USB identity. A signed inventory request must accept
the existing pairing key before the preference is saved. The car name, history,
key and the other connection's details stay intact. Subsequent switches reuse
those saved details. A failed or cancelled check keeps the previous preference.
Each operation uses the selected method without automatic fallback. A Wi-Fi
failure offers a short availability/USB hint.

USB access runs only while App Manager is open and the phone app is in the
foreground. USB does not install Manager on a bare head unit; use the existing
installer for that first step.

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
When starting an accessory application through Manager, Manager yields USB to
its host and resumes listening once ownership is free. Stop the active accessory
app or use Release USB when switching outside that flow. An app's host refuses startup if it cannot prepare its declared
accessory channel. A phone already in an earlier AOA identity needs unplug/replug;
Manager does not reset or take over that identity. Old accessory hosts predating
the lease must be stopped before using this candidate.

Implementation: `PhoneChannel` carries bounded framed HTTP over an established
stream, independent of dial/accept direction; `PhoneUsb` adapts QNX AOA and Apple mux. WebServer
supplies each logical request's immutable target/transport context to the shared
phone API. `UsbAccessoryLink`, `UsbWire` and `UsbHttp` adapt Android consent, native
buffering and streams. `car/transport.ts` owns per-car method selection and shared
operation lifetime. Signing and all feature operations share existing sessions.
The iPhone adapter listens on loopback TCP port 17651 while a cable action is active.
The car connects through the Apple vendor interface ff/fe/02 using an original
bounded mux v1/v2 implementation. USB transfers carry complete mux packets; the
same framed HTTP, local approvals, per-car selection and signing domain are used.
The app closes its listener and stream on backgrounding or protected-data lock.

Apple access is a hardware-validation candidate: use the current USB configuration,
require replug if the phone was present when Manager opened, and refuse a missing
mux interface or failed/busy pipe. No configuration change, device reset, Apple
service launch, lockdown pairing record or OEM Apple driver stop is performed.
The cooperating Manager lease cannot establish exclusive ownership against OEM
iAP2/CarPlay. Stop wired CarPlay before plugging into Manager and bench-test that
the mux interface is free; concurrent OEM access is unproven.
See [iPhone acceptance and recovery](usb-phone-apple-access.md).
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
Android store build is required for native changes. The iPhone adapter requires
a new signed iOS build; JavaScript-only updates cannot add either native adapter.
