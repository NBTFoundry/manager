<!-- SPDX-License-Identifier: MPL-2.0 -->
# USB phone access

In App Manager open Settings → Pairing → Add Phone → USB. Connect a data cable,
unlock the phone, open NBT Manager and choose Pair via USB. Allow any system
USB prompt; answer Yes on the car to pair that phone. USB pairing
uses no QR or comparison digits. Installation and removal keep their car-side
approvals. Wi-Fi remains a separate choice in Add Phone.

Settings → Pairing → Connection chooses which transports the manager may
use, persisted across openings and reboots (`state/manager/phone-connection`):
Automatic (both, the default), Wi-Fi only, USB only, or Off. Wi-Fi only
never claims, switches or resets USB, so a standalone wired Android Auto
keeps the cable; USB only never listens on Wi-Fi or brings the Wi-Fi Direct
group up for phones; Off runs no phone listener at all (installed
applications keep running). A change applies to the open manager and to
the door agent within about a second; a transport the mode forbids is not
silently fallen back to — Add Phone does not offer it, and a request over
it is refused naming the mode ("Connection is set to …") until the mode
allows it. Release USB remains the temporary, this-opening release under
Automatic/USB only; switching Connection away and back does not undo it.

App Manager listens for paired phones over both Wi-Fi and USB whenever the
connection mode, the interfaces and accessory ownership allow. Choosing a pairing method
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

USB access needs the phone app in the foreground. From NBT Manager 0.37.0 it
works with App Manager closed too: the door (the worker's `--door` mode,
running from start-up for the phones on Wi-Fi) listens on the cable as the
worker does, answers what the door answers on Wi-Fi, and opens App Manager for
a signed `/v1/wake`. It has the cable only while USB is on (`Release USB`
turns it off until App Manager opens again), and yields it: a process that
finds the port taken leaves word (`usb::Ownership::acquire`, a marker file),
the door lets go within a quarter of a second and tries again 5 s later, and
it never asks itself. App Manager's worker, wired Android Auto and every
accessory application take it that way. The door serves only apps that ask for
a window of frames (phone app 0.10.1, which also allows `/v1/wake` on the
cable): an older app is answered RESET, as when nothing listened. The phone
asks `/v1/wake` first: the worker refuses it (404, App Manager is open), the
door answers it; while App Manager opens, the cable changes hands and the
phone starts a session again on the same stream. With USB on, the door sends
Manager's accessory identity to every Android phone plugged in, at any time.
USB does not install Manager on a bare head unit; use the existing
installer for that first step.

The car shows unlock/open-app/reconnect guidance while waiting. A silent phone
cannot reveal its lock state conclusively. The initial wait is five minutes;
local approval gets its own 60 seconds after the proposal arrives. Detach removes
an unapproved proposal while preserving the initial wait. Unlock without detach
can resume; detach/reconnect may require retrying Pair via USB on the phone.
A heartbeat detects a silent app within ten seconds; a returning native app
re-handshakes even if USB never re-enumerated.
The phone app opens the accessory once per plugging in and keeps that stream:
a read on an Android accessory cannot be interrupted, so a stream closed under
it leaves the accessory unusable, or the old read takes the car's next answer
(the phone then says "Plug in the USB cable", seen in a car). Ending a session
on the phone (a failed request, the idle release) keeps the stream and its
heartbeat; the next action sends HELLO again on it. Android keeps the cable in
the background as it keeps Wi-Fi, so saving a log through another app does not
cut it. Only a stream that failed is closed and opened again.
The phone cannot see App Manager close: a session it still holds when App
Manager reopens is refused with RESET on its next request, and the phone
handshakes again on the retry.
After an uncertain transfer, refresh status before retrying a mutation. Approved
installation work runs on the car independently of the phone connection.

USB is optional background work. Manager opens and its menus, Wi-Fi requests
and application launches remain usable without a cable, while USB is unavailable,
or while USB initialization/cleanup is slow. The main menu never prompts for a
USB phone. Plug/unlock guidance belongs only to an explicit Add Phone → USB
screen. Physical failures retry with a two-second backoff. An application's
detached host handles USB preparation and waits briefly for a prior owner's
background cleanup; the Manager control loop does not wait for that handoff.

Descriptor setup treats every nonnegative `fcntl` result as success. QNX's
`F_SETFD` returns the previous descriptor flags: setting `FD_CLOEXEC` again can
return 1. Both the USB pump and the established phone channel set this flag;
rejecting the repeated successful call closes a newly opened USB stream.
`make vm-usb-test` checks this against the real QNX kernel as well as ownership
and nonblocking adapter lifetime.

On QNX the shared USB owner is a local process-owned name claim. It releases on
normal shutdown and process death; it does not depend on file locks in shared
memory. `make vm-usb-test` exercises exclusion, handoff and crash recovery on the
QNX 6.5 kernel, alongside the host ownership regression in `make test`.

Wired Android Auto and Manager USB have one cooperating cross-process lease.
An application that requires `accessory` takes it when its host starts; one
that only lists it as optional (Android Auto) takes it at its first HELLO, so
wireless Android Auto, which never says HELLO, leaves the cable to the phone
app. When starting an accessory application through Manager, Manager yields USB to
its host and resumes listening once ownership is free. Stop the active accessory
app or use Release USB when switching outside that flow. Every start of an
application's host hands USB over, the restart after its update included. When
USB still cannot be had, an application that requires `accessory` is refused; one
that lists it as optional (Android Auto, wireless too) starts without it. After
the wired session releases its lease, Manager resets the leftover Android
accessory once and sends its own identity again. A Manager phone already in
accessory mode is discovered when the listener starts, so opening after plugging in does not require
unplug/replug. An active accessory application's lease is respected; Manager
retries in the background after the owner releases it. Old accessory hosts
predating the lease must be stopped before using this candidate.

Implementation: `PhoneChannel` carries bounded framed HTTP over an established
stream, independent of dial/accept direction; `PhoneUsb` adapts QNX AOA and Apple mux. WebServer
supplies each logical request's immutable target/transport context to the shared
phone API. `UsbAccessoryLink`, `UsbWire` and `UsbHttp` adapt Android consent, native
buffering and streams. `car/transport.ts` owns per-car method selection and shared
operation lifetime. Signing and all feature operations share existing sessions.

Speed: every DATA frame (4 KiB at most) is answered by one ACK, and a side
leaves at most a window of them unanswered. The window is one frame unless the
phone asks for more: the id of a session's first OPEN is `0x57000000` + its
window in bits 16 to 23 + 1 (an older manager takes it as any id and stays at
one), and a manager that knows answers with a HEARTBEAT frame whose id is the
window both sides use for that session, 16 at most. An app that does not ask
gets none, so each side works with an older other side. The streams between
the USB pump, the channel and the web server have room for a window of whole
frames, and an iPhone's stream carries segments up to its window without
waiting for each acknowledgement. The debug log has one line for each request
of 256 KiB or more (`USB phone request: ... bytes in, ... out, ... ms`): what
the cable carried and how long it took.
The iPhone adapter listens on loopback TCP port 17651 while a cable action is active.
The car connects through the Apple vendor interface ff/fe/02 using an original
bounded mux v1/v2 implementation. USB transfers carry complete mux packets; the
same framed HTTP, local approvals, per-car selection and signing domain are used.
The app keeps its listener and the car's stream while it is in front, and sends
HELLO again on that stream for a new session; it closes both on backgrounding
or protected-data lock, as iOS requires.

iPhones are left to iDrive until the driver asks for one: Apple devices are
listed and opened only while Add Phone → USB shows, and from then on once an
iPhone running the phone app answered (`state/manager/phone-usb-apple`, cleared
when the last phone is removed). iDrive's iPod driver selects a configuration
without the mux interface, so opening an iPhone selects the lowest configuration
that has it, three times at most per plugging in; iDrive's own iPod connection
to that phone is then off until it is replugged. No device reset, Apple control
request, service launch, lockdown pairing record or OEM driver stop. A closed
phone app refuses the connection: the car asks again every 2 s on the same link.
Not run on a car yet: the debug log's `accessory: USB … configuration` lines say
what the head unit found.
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
