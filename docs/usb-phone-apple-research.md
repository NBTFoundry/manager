<!-- SPDX-License-Identifier: MPL-2.0 -->
# Future iPhone USB access: usbmux research

Implementation update: [the Apple USB candidate](usb-phone-apple-access.md) now
implements the app listener and QNX mux adapter. The feasibility and distribution
gates below remain open; the design-only statements describe the research stage.

Research only, 2026-12-05. Read alongside [the USB phone plan](usb-phone-plan.md).
No implementation, build, device operation or compatibility test was performed.
Upstream links below describe the maintained source observed on this date;
`master` links can change. Recommendations are proposed architecture, not
claims about supported iPhone or vehicle behavior.

## Decision and evidence boundary

**Keep an Apple adapter seam, but do not advertise iPhone USB support yet.**
usbmux is a credible host-to-phone byte-stream candidate. Its maintained
[daemon README](https://github.com/libimobiledevice/usbmuxd/blob/master/README.md)
describes connections to listening localhost sockets on iOS, independently of
USB tethering. That establishes upstream's intended function, not an Apple
guarantee for arbitrary App Store apps on current stock iPhones.

Apple exposes ordinary incoming TCP connections through
[NWListener](https://developer.apple.com/documentation/network/nwlistener) and a
[specific local address and port](https://developer.apple.com/documentation/network/nwparameters/requiredlocalendpoint).
A foreground iOS app can therefore implement the listener using public network
APIs, with loopback binding as the proposed scope. These APIs do not document a
usbmux registration step or a special usbmux entitlement. **The missing evidence
is that this exact listener is reachable over usbmux in a distribution app on a
stock phone, with Developer Mode off and no private entitlement.** No primary
Apple documentation found in this investigation guarantees that combination.

Do not turn this absence of a guarantee into a claim that the combination is
impossible. Conversely, an `iproxy` demonstration, a jailbreak SSH daemon, a
system lockdown service or a development runner does not prove that combination
works. Runtime reachability and App Store suitability are separate gates.
Apple's [DTS guidance on USB communication](https://developer.apple.com/forums/thread/790192)
also says the host/device protocol is undocumented and advises against relying
on it. Keep this as an experimental future adapter, not an Apple-supported
accessory contract.
Apple's [review guidelines, 2.5.1 and 2.5.4](https://developer.apple.com/app-store/review/guidelines/#software-requirements)
require public APIs used for their intended purposes and appropriate background
behavior; public socket use alone does not establish approval of this product.

Context7 was resolved first and returned matching documentation for
`/libimobiledevice/libusbmuxd`, `/libimobiledevice/usbmuxd`, and
`/websites/developer_apple_network`. Queries covered port connection, USB framing
and iOS listeners. Source inspection and Apple documentation below are the
authority for the findings; Context7 supplied no Apple guarantee for the missing
stock-phone/distribution combination.

## Direction and the three framing layers

The head unit remains the **USB host**, the iPhone the USB device. The host
actively connects to a **listening TCP port on the phone**. This is the opposite
socket-establishment direction from the current Android mobile client connecting
to the car's HTTP listener. Once connected, data travels both ways; socket
establishment does not decide which peer issues application requests.
[`usbmuxd_connect`](https://github.com/libimobiledevice/libusbmuxd/blob/master/src/libusbmuxd.c)
connects to the local daemon, sends a device handle and port, waits for success,
and returns the connected descriptor. It does not open a phone-to-car listener.

Keep these layers separate:

| Layer | Source-established behavior | Consequence |
| --- | --- | --- |
| Host client to local daemon | A 16-byte header contains length, version, message and tag. Version 0 uses binary commands; version 1 uses plist messages. `Connect` identifies a device and destination port; that port is in network byte order. | This is local IPC, not what the head unit sends directly to the iPhone USB endpoint. |
| Host daemon to iPhone | Bulk USB carries mux packets, version negotiation and TCP-like connection state. | A QNX USB implementation needs the mux protocol engine as well as endpoint access. |
| NBTFoundry stream | Proposed versioned request/reply envelope over the resulting reliable stream. | Share this with AOA above its platform transport; do not expose usbmux packet details to operations. |

For host IPC, see the
[protocol structures](https://github.com/libimobiledevice/usbmuxd/blob/master/src/usbmuxd-proto.h)
and [daemon command handling](https://github.com/libimobiledevice/usbmuxd/blob/master/src/client.c).
The header integers are used directly in host byte order by this implementation;
the destination port is explicitly converted with `ntohs`. After `Connect`
succeeds the connection carries service bytes, rather than a new plist wrapper
around each application write.

For USB wire framing,
[`device.c`](https://github.com/libimobiledevice/usbmuxd/blob/master/src/device.c)
uses an 8-byte mux header for the older version and a 16-byte header for version
2: protocol, total length, `0xfeedface`, and 16-bit transmit/receive sequences.
Those wire fields use network byte order. Protocols include version (0),
control (1), setup (2) and TCP (6). The host sends SYN to a device port and tracks
sequence, acknowledgement, windows, reset and buffering; this is not raw HTTP
over a bulk pair or a general IP interface. USB fragmentation and reassembly
matter. Upstream's
[`usb.h`](https://github.com/libimobiledevice/usbmuxd/blob/master/src/usb.h)
sets a 16 KiB receive chunk; that is an implementation limit, not a universal
NBTFoundry application-message size. Keep USB packet framing, stream framing and
request lengths independently bounded. None of these version numbers is the
NBTFoundry envelope version.

## Apple host trust is separate from application authentication

There are three distinct decisions:

1. **Wired data access.** iOS allows the physical data connection according to
   the device's accessory settings and lock state.
2. **Apple host pairing.** The phone trusts this computer/host for Apple
   services. [Apple's physical pairing model](https://support.apple.com/guide/security/physical-pairing-model-security-secadb5b6434/web)
   requires user unlock, acceptance and passcode entry; services requiring
   pairing also have recent-unlock restrictions.
3. **NBTFoundry pairing.** The app proves possession of its own key and the
   driver approves that proposal on iDrive. Apple trust never replaces this.

An arbitrary app port is not a lockdown `StartService` service name. The generic
[`Connect` path](https://github.com/libimobiledevice/usbmuxd/blob/master/src/client.c)
does not itself perform a lockdown pair or request a named Apple service.
[`libusbmuxd`](https://github.com/libimobiledevice/libusbmuxd/blob/master/src/libusbmuxd.c)
likewise does not require the caller to submit a pairing record to connect to a
port. This is evidence about host implementation, **not proof that iOS permits
an arbitrary app tunnel before trust**, nor proof that every app port requires
trust.

The daemon's
[`preflight.c`](https://github.com/libimobiledevice/usbmuxd/blob/master/src/preflight.c)
separately opens lockdown, checks a saved host identity/session, can initiate
pairing and wait for trust notifications. It can also make a device visible
while waiting for trust or after some preflight failures. A build without
preflight exposes devices directly. Therefore enumeration or a daemon device
handle is not a trustworthy `paired` or `ready` state. Disabling preflight does
not bypass iOS restrictions. Test the app port both before and after host trust
to establish the actual prerequisite rather than hard-coding an assumption.

If host pairing is necessary, records need a separate, least-privilege storage
and lifecycle design. They are not NBTFoundry's P-256 phone records.
[Lockdown pairing source](https://github.com/libimobiledevice/libimobiledevice/blob/master/src/lockdown.c)
generates host/system identities and certificates, removes private keys from
the outgoing pair request and persists the resulting record. The
[key-generation code](https://github.com/libimobiledevice/libimobiledevice/blob/master/common/userpref.c)
stores host/root private keys and certificates in that record. These are
sensitive host credentials, not harmless discovery data. The
[daemon configuration store](https://github.com/libimobiledevice/usbmuxd/blob/master/src/conf.c)
is another persistence boundary.

Recommendation: keep any required records private to the Apple helper, protect
them from app/HTTP access and logs, and define explicit removal/recovery. Do not
copy a user's desktop pairing record or request broader Apple services just to
make an app tunnel. Apple's
[trust explanation](https://support.apple.com/en-gb/109054)
describes access extending to personal content and explains that trust survives
reconnects until reset/erasure. Describe this separate consent accurately if the
product requires it. Revoking NBTFoundry access and resetting Apple host trust
are different operations.

## Foreground app, unlock and distribution restrictions

- **Developer Mode:** Apple's
  [Developer Mode documentation](https://developer.apple.com/documentation/xcode/enabling-developer-mode-on-a-device)
  distinguishes Xcode/development-signed installs from App Store and TestFlight
  distribution, which do not require it merely to run. This does not establish
  usbmux availability to an app with the mode disabled. A development-only
  success must not become a release prerequisite hidden from users.
- **Listener scope:** propose a fixed, app-specific high port bound only to
  loopback, with a bounded version handshake and one active manager stream.
  Avoid wildcard LAN exposure, Bonjour advertising and arbitrary proxy targets.
  Confirm IPv4/IPv6 behavior experimentally. Apple documents listener creation,
  not a usbmux-specific bind address guarantee.
- **App lifetime:** Apple says most apps are suspended shortly after entering
  the background; a requested
  [background execution extension](https://developer.apple.com/documentation/uikit/extending-your-app-s-background-execution-time)
  is finite and expires. A socket is not a general continuous background
  execution entitlement. Require the app visible and awake for the first
  supported workflow; no assumption of USB auto-launch, wake or listening after
  suspension/force-quit. Disconnect cleanly, then query operation status after
  foreground reconnect instead of replaying uncertain mutations.
- **Lock and accessory access:** current
  [Apple wired-accessory guidance](https://support.apple.com/en-us/111806)
  defaults to requiring unlock for a new connection. USB-C devices can have
  always-ask/new-accessory prompts; Lightning has different choices. Apple
  recommends unlock then reconnect if recognition still fails. An established
  physical connection can remain after relock, but that does not keep an app
  executing or its protected signing key available. Do not mandate weakening
  the user's accessory setting or promise a universal one-hour rule.
- **Additional policy:** Apple's
  [Lockdown Mode guidance](https://support.apple.com/en-gb/105120)
  requires unlock for device connections. Treat policy restrictions and app
  availability separately from cable absence. A silent port cannot identify
  which restriction caused the silence. Show “Open and unlock your phone” as
  recovery guidance unless the adapter has a definite reason code.

## QNX 6.5 and ownership

The daemon is not a ready-made QNX backend. Its
[`configure.ac`](https://github.com/libimobiledevice/usbmuxd/blob/master/configure.ac)
requires libusb-1.0, libplist and libimobiledevice-glue, plus libimobiledevice for
default preflight. The upstream README lists tested Linux, macOS, Windows and
Android platforms, not QNX. The
[libusb platform list and portability statement](https://github.com/libusb/libusb/blob/master/README)
also do not establish QNX 6.5 support. Porting the client library alone leaves
the USB daemon/backend missing.

Locally, [Usbdi](../include/nbt/usb/usbdi.hpp) already selects the car's
libusbdi entry points. [AccessoryPort](../include/nbt/usb/accessory_port.hpp)
includes AOA device matching, switching and OEM AOA-driver ownership, so it
cannot simply be called an Apple adapter. Reuse an extracted USB I/O boundary
where useful; do not send AOA vendor requests to an iPhone or reuse the Android
identity. QNX 6.5 headers, ABI, alignment, cancellation and callback lifetime
need a dedicated audit before choosing a port or implementation.

Upstream
[`usb.c`](https://github.com/libimobiledevice/usbmuxd/blob/master/src/usb.c)
selects the Apple mux interface (class/subclass/protocol `ff/fe/02`), claims
bulk endpoints, manages asynchronous transfers and may change configuration or
detach other drivers. Those operations are ownership-sensitive on an OEM head
unit. Do not transplant its desktop configuration policy blindly. Prefer a
compatible existing configuration and return busy/unsupported when safe access
cannot be established; configurations and mode changes need bench evidence.

Proposed future choices are a private helper hosting a maintained mux engine
with a QNX libusbdi backend, or a separately scoped protocol implementation over
that backend. Neither is implemented or cross-compiled here. The upstream
[daemon source license](https://github.com/libimobiledevice/usbmuxd/blob/master/src/device.c)
is GPL-2.0-only OR GPL-3.0-only; the
[client library](https://github.com/libimobiledevice/libusbmuxd/blob/master/src/libusbmuxd.c)
uses LGPL-2.1-or-later. Decide dependency/distribution boundaries before copying
code into the manager; a process boundary alone is not a licensing conclusion.

Apple lists iAP2 and CarPlay as MFi technologies in its
[MFi FAQ](https://mfi.apple.com/faqs/). Its
[program eligibility guidance](https://mfi.apple.com/en/who-should-join.html)
explicitly includes iAP2-over-USB accessories and USB CarPlay vehicles. The
[External Accessory framework](https://developer.apple.com/documentation/externalaccessory/)
communicates with supported MFi accessories and requires coordination with
their manufacturer. It is not a public generic usbmux API or Android AOA
replacement. Existing OEM CarPlay/iAP2 functionality grants neither an
NBTFoundry accessory protocol nor permission to reuse OEM credentials.

Use the plan's cross-process USB ownership seam for Apple too, conservatively
covering configuration changes and competing OEM phone services. First support
may report “USB in use”; do not kill an unidentified OEM owner or reset the
phone to steal it. Interface sharing, simultaneous CarPlay/music, clean handoff
and restoration after crash/unplug remain unproved. Mux supporting several
logical TCP ports does not prove several USB drivers can own the same interface.
This research does not determine MFi eligibility/exemption for a usbmux product.

## Preparatory seams to preserve now

These are compatible with the Android work without implementing Apple support:

1. **Separate connection establishment from request direction.** Allow an
   adapter to deliver an already-open bidirectional stream, whether the phone
   or head unit established it. Android AOA and a future host-connected Apple
   stream feed the same session/envelope boundary.
2. **Keep the phone the operation initiator.** For Apple, the foreground app
   listens; the head unit connects, then both negotiate the NBTFoundry stream.
   The phone's existing `Link.request` sends request-open/data/end records over
   that accepted connection. The car dispatches their HTTP bytes to the worker
   and returns reply records on the same connection. No phone-originated USB
   TCP connection to the car and no iPhone AOA mode are required by this design.
3. **Reuse protocol semantics above that stream.** Preserve signatures, nonce
   serialization, routes, upload/download streaming, cancellation and local
   approval. The planned logical-request ID, reset and end records let an HTTP
   connection close without destroying the carrier. Handle early refusal and
   backpressure in both directions. Reuse the transport-specific signature
   context/target from the shared USB plan, never the iPhone's listener port or
   a fake Wi-Fi address as car identity. Stream acceptance grants no approval.
4. **Represent capability and readiness separately.** A saved car's USB choice
   stays generic; composition selects AOA or Apple and can report unsupported.
   Apple can distinguish physical permission, host trust, app-not-open,
   transport-ready and NBTFoundry-paired when evidence allows. Keep native
   handles, device identifiers, entitlements and Apple pairing records outside
   shared car/session/operation modules. No Wi-Fi fallback for a saved USB car.
5. **Keep worker trust independent of adapter privileges.** A future USB helper
   receives only bounded request/reply access to the phone API, no GUI approval
   descriptor and no general worker proxy. Locally approved phone keys remain
   the authority; the head unit initiating a socket changes none of that.
6. **Exercise both roles with fake streams.** Host-connect/phone-accept and the
   existing carrier should run the same request contract. Cover reconnect,
   stale request IDs, detach, early response, cancellation and wrong target.
   This is preparation for a feasibility gate, not evidence that iOS works.

The current [mobile session](../../mobile-app/src/protocol/session.ts) already
has `Link` and `Signer`, but validates a numeric network host and a Wi-Fi nonce
domain. Preserve these useful seams while making the planned USB identity and
carrier lifetime explicit. Screens and feature operations should not acquire a
dependency on AOA accessory types or on who called socket connect.

## Required future evidence before committing to Apple support

1. On a stock iPhone, install a distribution-signed/TestFlight app using only
   public listener APIs. Verify the exact entitlements; turn Developer Mode
   off, disconnect Xcode and use no jailbreak or development tunnel. Prove a
   loopback-bound app-specific port accepts host usbmux connections and sends
   bounded data in both directions. Record phone, connector, iOS, app build,
   host library revisions and bind address. Then separately validate an App
   Store distribution/review path; TestFlight success is not that guarantee.
2. Test never-trusted and trusted hosts, denied/revoked trust, accessory prompts,
   fresh boot/first unlock, relock, foreground/background/force-quit and
   unplug/replug. Determine which permissions are actually needed for the app
   port, without inferring them from a working lockdown service. Confirm no
   Wi-Fi, Personal Hotspot or developer-only service supplies the connection.
3. Only after phone feasibility, evaluate a QNX helper/backend on a bench:
   configuration ownership, transfer cancellation, OEM restoration, compatible
   firmware/ports/cables and iAP2/CarPlay handoff. A desktop proof, host unit
   tests or QNX cross-build alone establishes none of these vehicle results.

Until these gates pass, retain Apple as an unimplemented capability with clear
unsupported behavior; the Android deliverable need not depend on its outcome.
