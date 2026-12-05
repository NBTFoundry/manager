<!-- SPDX-License-Identifier: MPL-2.0 -->
# Phone pairing and manager access over USB

Design investigated 2026-12-05 against manager `0912b05` and mobile-app
`8833246`. Android implementation now follows this design; see
[USB phone access](usb-phone-access.md) for the implemented scope and pending hardware checks. Android platform evidence and
remaining compatibility questions are in [the research note](usb-phone-android-research.md).
Android AOA is the first implementation. Apple usbmux is a planned future
adapter; this revision prepares its design only, with no Apple implementation,
dependencies, enabled capability or release commitment.
See [Apple usbmux research](usb-phone-apple-research.md) for the source evidence,
QNX backend options and deferred stock-iPhone/distribution acceptance tests.

## Proposed result

An Android phone plugs into the head unit's data-capable USB port, pairs without
a QR code, and uses the cable for normal manager operations. This works without
head-unit Wi-Fi antennas, credentials, an access point or an IP connection.
Use **Android Open Accessory (AOA)**: the head unit is the USB host, the phone
the USB device. USB debugging is unnecessary; Android's USB consent still
applies. These roles and requirements are specified by
[AOSP](https://source.android.com/docs/core/interaction/accessories/aoa) and the
[Android accessory guide](https://developer.android.com/develop/connectivity/usb/accessory).

First release: foreground phone use, App Manager open on the car, one Android
phone, explicit USB activation on the car. Pairing and subsequent transfers are
one deliverable: pairing alone would leave antenna-less units unable to install
apps. Cover the existing worker operations: apps, packages, files, settings,
developer keys, companion pages, logs, crash reports and manager updates.
The manager must already be installed; the separate SSH-based installer is
outside this transport change.

## Driver and phone flow

1. On the car, open **App Manager > Settings > Pairing > Add Phone**, then
   select **USB** or **Wi-Fi**. USB opens its pairing window directly, without
   requesting a Wi-Fi SESSION or displaying a QR code.
2. Connect the Android phone with a data cable. The car advertises an
   NBTFoundry-specific accessory identity, for example manufacturer
   `NBTFoundry`, model `Manager`, version `1`. Android offers the matching app
   and access consent. If the phone is locked or cannot yet open the data link,
   show **Unlock your phone to continue** on the car and wait for it to become
   ready. Opening the app after plugging in works too.
3. In the phone app choose **Pair via USB**. Its native module opens the matching
   accessory, checks protocol compatibility, obtains a nonce and submits a
   P-256 pairing proposal over USB. No camera is opened or requested.
4. On iDrive, show **Pair this phone?** with its name and **No / Yes**. No
   six-digit code is generated or displayed for USB pairing, and the phone
   does not ask the user to compare anything. Only Yes on the car approves
   this exact pending phone/key proposal. Android's USB prompt remains its
   separate permission to access the accessory.
5. Save the car only after success, including its selected connection type
   (`usb` or `wifi`), then refresh its apps over that connection.
   Closing the 60-second pairing window leaves the USB connection available
   for normal signed operations until the manager exits or USB is released.
6. On later visits, selecting a USB car in the app shows **Plug in the USB
   cable** when disconnected, then uses that car's saved key after connection
   and any Android USB consent. Do not repeat Add Phone for a paired car.
   The head unit remembers that USB phone access was enabled locally and
   makes it available while App Manager is open, subject to ownership checks.
   Stop/release USB when finished. Existing optional automatic connection
   remains opt-in and follows the selected car's saved method.

Connection type belongs to each saved car, never a global app preference. A
phone can remember a USB car and a Wi-Fi car at the same time. Every operation
for a USB car uses USB only: no Wi-Fi joins, permission requests, retries or
fallbacks, even if Wi-Fi is available. If the cable is absent or removed, show
the plug-in prompt and reconnect state. Selecting a Wi-Fi car uses its saved
Wi-Fi flow. Changing the selected car releases the previous connection before
using the new car's method; another car's cable must not satisfy the request.

The first release deliberately requires manual opening of App Manager. USB
boot discovery/wake and sustained background phone operation can be designed
later without making the first cable workflow depend on a boot-time owner.

## Locked-phone handling

Unlocking the phone is part of the supported connection flow, not a precondition
the driver has to discover. Both first pairing and later USB connections show
**Unlock your phone to continue** on the car while waiting for the phone to
allow data access or use its key. Continue automatically when it becomes ready;
keep Cancel available and use bounded waits/retries. Do not lose the saved car,
replace a key, restart Add Phone or attempt Wi-Fi because unlocking is needed.
Start the short approval timeout once the phone is ready, with a separate bounded
wait for initial connection/unlock so it does not consume the approval window.

A silent USB device does not conclusively reveal its lock state. When the
adapter can report unlock-required, use that state; otherwise show the unlock
instruction as recovery guidance alongside waiting for the phone, rather than
claiming a verified diagnosis. If nothing enumerates, show **Plug in and unlock
your phone**. If unlocking still leaves data blocked, offer reconnect guidance.
Do not repeatedly reset the phone to try to bypass the lock.

Once the link works, request Android USB consent if needed and then show the
car's Yes/No approval. An unlock instruction grants neither consent nor pairing.
If the phone locks mid-action and communication stops, report unlock-required
or waiting again, preserve the action result and query status after reconnect.
An installation already approved on the car continues independently.

## Modules and platform seams

Keep pairing and manager operations generic, with Android AOA and future Apple
usbmux as separate adapters under the same USB connection choice.
Use the existing Wi-Fi adapter and a fake stream adapter to exercise the same
interfaces now; leave the real Apple adapter disabled until its feasibility
gates pass. Prepare fake accepted-stream cases as well as dialled-stream cases.
Do not put Android-specific device or permission types into shared interfaces.

1. **Car model and operation module.** Own the saved per-car connection type,
   selected car, pairing state, operation orchestration and user-facing outcomes.
   Depend on connection, signing and secure-storage interfaces supplied by the
   platform composition point. Use an opaque key reference in shared logic;
   native key protection details belong to the platform adapter. Preserve
   existing Android keys and records during migration.
2. **Session and protocol module.** Own canonical requests, signatures through
   the existing `Signer` seam, nonces, reply validation and USB record framing.
   Work on bounded data/streams without UI, Android SDK, Wi-Fi join or QNX USB
   dependencies. Keep per-connection context immutable while a request runs.
3. **Connection module.** Hide discovery, opening, reconnect, cancellation and
   cleanup behind a small interface: open a saved target, issue requests through
   the existing `Link`, observe normalized state, and close. Expose capabilities
   and semantic states such as waiting-for-cable, unlock-required,
   consent-required, trust-required, open-phone-app, ready, busy and lost.
   The module must hide native event ordering, buffering and permission
   mechanics from callers. Select exactly
   the saved car's method; do not make fallback a driver policy.
4. **Platform adapters.** Android AOA owns accessory enumeration, identity
   matching, attach/detach, consent, native I/O and unlock-related observations.
   Wi-Fi owns network acquisition/binding. Native key/storage adapters retain
   their platform rules. Only the composition point selects platform adapters;
   screens and operation flows do not branch on Android or call USB APIs.
   A future iOS usbmux adapter accepts a host-opened stream through its native
   listener; physical connection direction does not reverse protocol roles.
5. **Head-unit connection adapters.** Feed generic request streams and transport
   context into the shared phone API. QNX AOA owns USB switching, ownership and
   endpoint I/O; a future QNX Apple adapter owns usbmux and Apple trust setup;
   network listeners own Wi-Fi sockets. The core phone/pairing logic
   handles a phone name, key, pending action and local Yes/No without knowing
   the phone OS or a USB driver. A future adapter can use the same seam.

Keep common UI/help text as phone/USB wording; platform-specific consent
instructions come from adapter capability/state mapping. The intended iPhone
path is Apple usbmux, with its own phone and head-unit adapters, not Android AOA.
Keep native transport capabilities separate from the user's saved USB/Wi-Fi choice.
Unsupported combinations get a clear result, never an implicit Wi-Fi fallback.
Use cohesive modules with explicit resource ownership, not a general plugin
framework or a new inheritance hierarchy for every operation. Tests and
production callers use the same interfaces.

## Future Apple usbmux adapter (preparation only)

Keep **USB** as the user's per-car connection type. `android-aoa` and
`apple-usbmux` are internal adapter capabilities, not extra pairing menu choices
and not a reason to migrate a car to Wi-Fi. Android remains the only USB
implementation in the first release. Unsupported Apple USB reports unavailable
clearly until the real implementation is separately enabled.

Enforce cable-only discovery and connections even if a usbmux provider also
offers network-paired devices. A future libusbmuxd adapter must request USB
devices only and reject network connection types, with no network retry.
[Upstream connection types](https://github.com/libimobiledevice/libusbmuxd/blob/master/include/usbmuxd.h)

The host-side usbmux path connects to a listening localhost port on the iPhone,
as described by [upstream usbmuxd](https://github.com/libimobiledevice/usbmuxd).
Plan for the foreground iPhone app to expose a narrowly scoped listener and for
the head unit to dial it. Once established, this is a bidirectional stream: the
phone still requests manager actions, and the head unit still serves them and
owns approval. The phone listener is a transport rendezvous, not a second
manager HTTP server. Bind it to loopback, use an agreed fixed app port and
validate the common handshake before admitting traffic; exact reachability on
stock supported iOS is a required future proof, not an assumption.

Prepare the common connection interface around an established byte channel,
not an Android accessory descriptor or an assumption that the phone calls
connect(). The same versioned envelope, identity handshake, signing domain,
request serialization, bounded transfers and cancellation can run over AOA or
an Apple usbmux stream. Neither the iPhone loopback port nor a transient USB
device handle replaces `usb:<car-id>:worker` as the signed logical target.

Plan three separate consent stages: unlock/allow the wired connection, Apple
host trust when required, then NBT Manager's **Pair this phone? No / Yes** on
iDrive. Show **Unlock your phone to continue**, **Trust this car on your
iPhone**, or **Open NBT Manager on your phone** as appropriate. Apple defines
unlock/reconnect behavior in its [wired accessory guidance](https://support.apple.com/en-us/111806).
Do not treat Apple's trust pairing as authorization for NBT operations or
consume the short NBT approval window while waiting for it.
Prove whether the app-specific port actually requires host trust before adding
lockdown pairing: upstream port connection and trust preflight are separate.
Do not request broader Apple-service access solely to make the app tunnel work.

If required, keep Apple host identity and lockdown pairing material in an
adapter-owned private store, separate from NBT's per-car P-256 keys and
trusted-phone records.
Plan explicit cleanup/revocation semantics for both kinds of trust. Never expose
pair records, device identifiers or native errors through generic logs or the
phone protocol. Apple USB detection must not send AOA switch requests or take
over an OEM iAP2/CarPlay session; use a device/interface ownership lease and
return busy until a deliberate handoff is possible.

The QNX adapter needs a real USB/backend feasibility assessment. Upstream
`libusbmuxd` is a client of a host daemon, not a QNX USB driver; adding only
that library is insufficient. Evaluate a separately supervised usbmux helper
with an io-usb backend, private IPC and explicit lifecycle, rather than linking
daemon internals into the manager worker. Choose the actual dependency/backend
approach only after the future spike, including its distribution requirements.

Future enablement gates: a stock iPhone running a distribution-like foreground
app with public APIs; a desktop usbmux proof to its app port without jailbreak,
private entitlements or a developer-only service; current iOS trust/unlock and
reconnect tests; a QNX 6.5 ARMv7 host/backend proof; OEM USB ownership/handoff;
then the common pairing/operation/recovery contract on physical hardware.
Do not assume usbmux can launch the iPhone app or keep it running in the
background. These checks are deferred; none should block Android delivery.

Treat usbmux as an experimental future path, not an Apple-supported accessory
contract: Apple's DTS guidance says the host/device protocol is undocumented
and advises against depending on it. Public phone-side networking APIs alone
do not establish Apple support or App Store acceptance for the full solution.
[Apple Developer Forums](https://developer.apple.com/forums/thread/790192)

The existing iOS signing adapter already keeps car keys usable only while
unlocked ([DeviceKeyModule.swift](/home/mobyfab/src/NBTFoundry/mobile-app/modules/device-key/ios/DeviceKeyModule.swift)).
Map key-locked to the same unlock-required flow even when the USB stream stays
connected; restoring data transport alone does not mean signing is ready.

Preparation belongs in Android's future generic-interface work: fake streams
must exercise both dial and accept establishment, delayed unlock/trust/app-open
readiness, cancellation before readiness, wrong-car identity, duplicate channels
and detach. The same signed request/reply fixtures must pass in both directions
of stream establishment. Verify that network-discovered Apple devices never
satisfy a USB target. Add no Apple library, production listener, lockdown code
or active dependency as part of Android delivery.

## Existing foundations and actual gaps

- [accessory-bridge.md](accessory-bridge.md),
  [AccessoryPort](../include/nbt/usb/accessory_port.hpp) and
  [accessory_switch.cpp](../src/usb/accessory_switch.cpp) already provide
  QNX libusbdi enumeration, AOA requests 51/52/53, bulk transfers and reconnect
  events. Reuse this machinery; do not build a second USB stack.
- The existing [AccessoryService](../src/process/accessory_service.cpp) is an
  application-host bridge, currently used by wired Android Auto. It is not a
  manager phone listener. Its IPC framing is between an app and its host;
  it does not define the new protocol sent to the Android manager app.
- [ui_input.cpp](../src/gui/ui_input.cpp) starts pairing by requesting a Wi-Fi
  `SESSION`; [phone_ui.cpp](../src/gui/phone_ui.cpp) requires `hasWifi()`.
  Add a USB path before those dependencies. A hidden or omitted QR is
  insufficient.
- [phone_api.cpp](../src/worker/phone_api.cpp) rejects pairing without a BSSID.
  [PROTOCOL.md](../PROTOCOL.md#paired-phone-http-protocol-1) signs numeric
  `IPv4:port` and returns `CAR <bssid> <address>` after pairing. USB needs a
  documented transport target and pairing identity instead of invented Wi-Fi
  values.
- [WebServer](../include/nbt/worker/web.hpp) associates connections with network
  listeners. Its existing connection/parser/staging code can serve USB streams
  after separating per-connection context from interface binding.
- Mobile [CarSession](/home/mobyfab/src/NBTFoundry/mobile-app/src/protocol/session.ts)
  already uses a `Link` interface, but signing, saved records, connection UI and
  [operations.ts](/home/mobyfab/src/NBTFoundry/mobile-app/src/car/operations.ts)
  assume Wi-Fi. Kotlin `HttpWire` can be reused above a buffered USB stream;
  `CarHttp` itself creates network sockets and needs a separate USB adapter.

## Transport and trust design

Keep one phone API and one pending-action/approval state per worker, shared by
Wi-Fi and USB. Authentication, revocation, package verification, digest-bound
approval, staging limits and transaction recovery remain in the current code.
A USB adapter may supply request bytes and receive replies; it never receives
the private GUI control descriptor or converts input into local approval.

Recommended wire approach: a small versioned USB envelope around the current
HTTP request/reply bytes. At most one request in flight per phone initially.
Define a handshake, request-open, data, half-close/end and reset/cancel, with
request IDs so late bytes cannot enter a replacement request. Each request
uses a fresh internal stream/socketpair feeding the existing HTTP connection
handler; HTTP connection close ends that logical request, not the USB cable.
Reject trailing bytes, unknown versions and invalid lifecycle transitions.
Handle an early HTTP refusal while upload bytes are still being sent.

Bound records and queues; start with each complete USB write no larger than
16 KiB, including its envelope. Frame parsing must tolerate split/coalesced
records. A native reader drains full USB transfers into a bounded buffer before
the HTTP or envelope parser reads individual bytes. Reading a frame header
directly from the raw accessory stream can lose the rest of the transfer.
API 36 adds preferred stream methods; supported older Android versions need the
descriptor-based path. [UsbManager reference](https://developer.android.com/reference/android/hardware/usb/UsbManager)

Before implementation, add exact byte fixtures to PROTOCOL.md for a USB-only
signature domain (proposed `NBT-REQ-USB-1`) and target such as
`usb:<car-id>:worker`. Reuse method, route, nonce, body length and SHA-256 fields
from the current signed request. The transport context, not untrusted frame
metadata, chooses the signature domain and expected target. Wi-Fi keeps its
existing `NBT-REQ-1` contract. USB signatures must fail on Wi-Fi and vice versa.
No head-unit loopback TCP listener, arbitrary proxy target or fake interface is
needed. The future iPhone's loopback rendezvous listener is separate from the
head unit's shared request handler.

Use a persistent random installation identifier for reconnects. The existing
[`state/manager/car-id`](../include/nbt/log/car_id.hpp) is a reusable 128-bit
identifier; move its access behind a general identity helper while preserving
the stored value, atomic storage and crash-report scrubbing behavior. Do not
use a VIN, Wi-Fi MAC, USB bus path or phone serial as the USB car identity.
AOA serial can carry this local identifier; it and handshake metadata are
discovery hints, not proof of authenticity. This preserves current phone-to-car
authentication; it does not add mutual car authentication or encryption.

Define USB pairing pending/success replies independently of Wi-Fi's digit-based
reply and legacy `CAR` line. USB pending reports waiting for local Yes/No;
success carries the persistent car identity. Adapt the phone's USB pairing
parser/follow flow without requiring digits. Preserve proof of possession of
the proposed key and the immutable, expiring action ID behind local approval;
bind it to the active USB pairing session and invalidate an unapproved proposal
on detach. The transport must not create an approval route for the phone.
Keep the existing Wi-Fi pairing contract separate.

Never merge records, replace a key or delete a car solely on an unsigned ID
match. Persist one selected connection type per car. Attaching a second method
to an existing car, or changing that method, requires an explicit future flow;
do not infer it from connectivity or silently migrate a Wi-Fi car to USB.

## USB ownership

An AOA session has one owner: manager USB or an application using `accessory`,
including wired Android Auto. Android Auto also uses AOA; its identity and
protocol cannot simply be shared with the manager app.
[Google's Android Auto AOA documentation](https://developer.android.com/training/cars/testing/dhu#connect-using-accessory-mode)

Add a common nonblocking cross-process ownership lease before AOA switching,
driver claiming or bulk endpoint use, honored by manager USB and existing
`AccessoryService`. A process-local singleton is insufficient. For v1 an active
app owner makes manager USB report **USB in use**; the driver stops the app
explicitly. Do not automatically stop it or reset an unknown accessory.
Retain ownership throughout a manager USB session, release on all exit/crash
paths, and restore the existing OEM-driver behavior when released.

Starting an accessory app while manager USB is held must also produce a clear
busy/release outcome; do not leave a running Android Auto app with a silent
dead channel. Verify the app-host startup/readiness path as part of this change.
The old AOA identity can survive closing a handle: require disconnect/reconnect
when a clean switch to or from Android Auto is necessary. Seamless handoff and
simultaneous use are not established by this investigation. Persist the locally
enabled manager USB mode for subsequent App Manager launches, but acquire its
lease only while the manager runs and USB access is active. Avoid claiming USB
at boot or scanning/switching unrelated devices while USB access is inactive.

## Mobile changes and lifetime

- Extend `modules/car-link` with cohesive native accessory discovery,
  permission, buffered I/O and request-transport components. Match only the
  NBTFoundry identity; enumerate on app open as well as handling attach intents.
  Declare the accessory hardware feature optional so Wi-Fi users keep access.
  Use the existing config plugin for manifest/resources.
- Store a discriminated per-car connection configuration: Wi-Fi contains its
  credentials/address; USB contains its persistent car identity and no Wi-Fi
  credentials. Migrate legacy records as Wi-Fi without losing keys or data.
  Persist the selected type across app restarts and use it for all operations,
  reconnects and optional automatic connection. Keep shared car/key metadata
  independent of the method, and show that method on the car's page.
- Adapt signing/session construction and operation lifetime centrally; feature
  screens continue calling the same operations. Wi-Fi keeps native network
  binding and destination checks. USB gets its own target/route checks and
  performs no Wi-Fi join, Wi-Fi permission request or network hold.
- Add USB availability, plug-in prompt, consent denied, unsupported phone, busy,
  unlock-required, detached, incompatible manager and reconnect states, with
  fixed error codes and current supported translations. Show unlock guidance
  on the car too. Opening USB pairing must not mount the QR scanner or show a
  comparison code. The car's pairing screen asks Yes/No.
- Use one native reader and serialized writer off the UI thread, bounded queues,
  progress, cancellation and streamed uploads/downloads. Detach must unblock
  I/O, close descriptors and discard incomplete staging. Do not automatically
  retry a mutation after an uncertain reply; query status first after reconnect.
- First release supports visible, screen-awake actions using the app's existing
  keep-awake behavior. Background/process death closes the phone link cleanly;
  a transaction already approved on the car continues independently. Recovery
  refreshes status. Sustained background transfer would separately require an
  Android lifecycle/service design; see [research](usb-phone-android-research.md).

## Implementation sequence and acceptance gates

1. **Hardware feasibility spike.** With a small Android test build and a
   controlled manager candidate, activate USB explicitly, switch using the new
   identity, obtain permission and exchange bounded bidirectional test data.
   Prove unplug/replug and OEM-driver release on a representative antenna-less
   unit. This is the first go/no-go gate before the full mobile refactor.
2. **Contract and ownership.** Specify the USB envelope, signature fixtures,
   identity/result extensions, Yes/No pairing contract and common owner lease.
   Build a host fake-accessory harness. Demonstrate old Wi-Fi clients still work
   and competing USB owners fail cleanly without stealing the phone.
3. **Worker and Android adapters.** Route USB streams through the existing
   phone API; add native consent/attach/I/O and typed mobile connection records.
   Add the specified Settings > Pairing > Add Phone > USB/Wi-Fi menu and USB
   pairing independently of Wi-Fi SESSION. Prove iDrive-only Yes/No approval
   without digits, revocation and reconnection with the same key. Verify saved
   USB mode on the head unit, plus mixed USB/Wi-Fi car records on one phone.
   After an app restart, a USB car without a cable must prompt to plug it in
   and make zero Wi-Fi join/permission/fallback calls. Switch between those
   cars, including with another car's USB cable present, without mixing keys,
   transport state or requests. Run the same connection/session contract through
   Wi-Fi, fake USB and Android USB adapters; verify shared operation logic has
   no platform conditionals or native USB dependencies.
4. **Full operations and recovery.** Run the same protocol contract through USB
   for packages, files, logs, settings and other worker routes. Cover progress,
   cancellation, slow reads/backpressure, truncated/malformed records, replay,
   wrong target, cross-transport replay, unknown/revoked keys and phone limits.
   Test detach before approval, during upload and after install approval;
   protect staged/reviewed work from competing Wi-Fi requests.
5. **Compatibility and release.** Run manager checks/host tests, relevant fuzz
   and sanitizers, QNX cross-build and the repository's GUI VM check when GUI
   rendering changes; mobile typecheck/lint/tests, Android module tests and
   native APK build. Then test physical Android phones on the minimum supported
   Android version, API 36+ and at least two OEM families with debugging off.
   Validate near-limit packages, file/log bytes, sleep/restart, locked-phone
   recovery, USB sticks/gamepads and wired Android Auto handoff. Plug in while
   locked and verify the unlock prompt on iDrive, then unlock and continue
   without restarting pairing. Cover consent after unlock, data blocked until
   reconnect, lock during an action and indistinguishable no-response cases.
   Verify none of these cases triggers Wi-Fi. Test manager
   update disconnect/reopen, retained car identity/trust and interrupted-install
   recovery. Host tests and cross-builds do not establish car compatibility.

Native changes require a **new signed Android store build**, not just a
JavaScript update ([mobile release rules](/home/mobyfab/src/NBTFoundry/mobile-app/AGENTS.md)).
Gate USB UI on native capability in older builds and preserve the generated
runtime version. Ship a compatible manager release and update protocol, phone
access, bench/car instructions, mobile UI/help and store/privacy wording where
connection behavior is described. First-use manager installation still uses
the existing installer or release-kit procedure.

## Remaining hardware questions

Source inspection supports AOA as the implementation path, but does not prove
the antenna-less units' port wiring, firmware USB ownership, Android OEM accessory
support or clean handoff from an already-switched Android Auto phone. The spike
must record head-unit firmware, phone/Android version, data port/cable and
permission/re-enumeration outcomes. No throughput figure or claim of physical
compatibility is established here.
