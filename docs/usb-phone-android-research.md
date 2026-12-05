<!-- SPDX-License-Identifier: MPL-2.0 -->
# Android phone USB transport research

Researched 2026-12-05. Planning only: no implementation, build, phone/car
operation, commit or publication. Context7 resolved official Android Developers
(`/websites/developer_android`) and queried accessory permissions, stream APIs
and background service requirements; the primary pages and AOSP source below
were also read directly.

## Recommendation

Use Android Open Accessory (AOA) bulk data as an additional transport for the
existing pairing and authenticated manager operations. Give it a distinct
NBTFoundry accessory identity and a native Android transport module. Reuse the
manager's USB machinery behind one explicit owner/arbitrator. Start with
foreground manager use and mutually exclusive wired Android Auto; simultaneous
operation is a separate, unresolved requirement.

This recommendation follows the host/device roles in the [Android accessory
guide](https://developer.android.com/develop/connectivity/usb/accessory),
Android Auto's [documented AOA
transport](https://developer.android.com/training/cars/testing/dhu#connect-using-accessory-mode),
and the local ownership model described below. AOA supplies bytes, not IP,
pairing approval or an authenticated identity. Keep those application contracts
above the transport; the host supplies the identity strings itself.

## Primary Android/AOSP findings

### Roles, switch and identity

- The head unit/accessory is the USB **host**, supplies bus power and enumerates
  the Android phone, which is the USB device. Use `android.hardware.usb`
  accessory APIs on the phone, rather than USB-host endpoint APIs. Runtime
  feature detection is needed. [Android accessory
  guide](https://developer.android.com/develop/connectivity/usb/accessory)
- Host sequence on endpoint 0: request **51**, vendor IN (`0xc0`), value/index
  zero, reads a two-byte little-endian protocol version; request **52**, vendor
  OUT (`0x40`), value zero, sends NUL-terminated UTF-8 identity fields indexed
  0–5 (manufacturer, model, description, version, URI, serial; at most 256
  bytes each); request **53**, vendor OUT, value/index zero, no payload, starts
  accessory mode. Wait for disappearance/re-enumeration; success of 53 alone
  does not establish a usable link. [AOA 1.0
  specification](https://source.android.com/docs/core/interaction/accessories/aoa)
- Data-only AOA exposes Google VID `0x18d1`, PID `0x2d00`; `0x2d01` adds a
  separate ADB interface. Use the accessory bulk pair, never ADB. USB debugging
  is unnecessary. AOA and MTP are not simultaneous; returning to MTP requires
  disconnect/reconnect. Always send a version: AOSP documents a system-process
  crash/reboot on Android 10 and below when a version-only matching app meets
  a missing version. [AOA 1.0
  specification](https://source.android.com/docs/core/interaction/accessories/aoa)
- AOAv2 retains the original app data interface; its added audio support is
  deprecated since Android 8. PIDs `2d02/2d03` are audio-only, while
  `2d04/2d05` include accessory data. Do not equate every `2d00–2d05` device
  with an available app bulk pair. [AOA 2.0
  specification](https://source.android.com/docs/core/interaction/accessories/aoa2)

### App attach, permission and lifetime

- Declare `android.hardware.usb.accessory`; an activity can match
  `USB_ACCESSORY_ATTACHED` with XML manufacturer/model/version metadata.
  Alternatively enumerate already attached accessories. Accepting the matching
  attach dialog grants access; otherwise check `hasPermission` and request
  access. USB permission is phone-side access consent, separate from approval
  on the car. [Android accessory
  guide](https://developer.android.com/develop/connectivity/usb/accessory)
- `getAccessoryList()` currently returns at most one accessory and may return
  null. `requestPermission(UsbAccessory, PendingIntent)` reports
  `EXTRA_PERMISSION_GRANTED` and grants temporary access until disconnect.
  Recheck after reconnect. [UsbManager
  reference](https://developer.android.com/reference/android/hardware/usb/UsbManager)
- Read/write off the UI thread; close resources on detach. The guide recommends
  a 16,384-byte receive buffer for a complete logical transfer. [Android
  accessory guide](https://developer.android.com/develop/connectivity/usb/accessory)
- **A native reader must consume transfers before parsing messages.**
  `openAccessory()` and the newer input-stream API explicitly warn that a
  partial read drops the remainder of that transfer. Do not read a four-byte
  frame header directly from the raw accessory stream. Drain into a full-size
  buffer, then parse a bounded accumulated byte stream. New
  `openAccessoryInputStream` / `openAccessoryOutputStream` arrived in API 36;
  the reference recommends them over the older descriptor API for performance.
  Keep an older-version path. [UsbManager
  reference](https://developer.android.com/reference/android/hardware/usb/UsbManager)

### Android Auto ownership and Android version concerns

- Google documents Android Auto's AOA connection in the DHU. This confirms
  shared transport technology, not a public multiplexing interface for arbitrary
  companion-app traffic. [Google DHU
  documentation](https://developer.android.com/training/cars/testing/dhu#connect-using-accessory-mode)
- A pinned AOSP accessory gadget driver uses an exclusive open flag and returns
  `EBUSY` for a second open; its reads cap at 16 KiB. This is implementation
  evidence, **not an OEM-wide compatibility guarantee**. The design must not
  assume two Android apps can independently open/read the same accessory.
  [AOSP `f_accessory.c`, `acc_open` and
  `acc_read`](https://android.googlesource.com/kernel/common/+/ca53b8f1b44ac5a5a9eec34e4c88c8c2cba0d49d/drivers/usb/gadget/function/f_accessory.c)
- Current AOSP's new stream API wraps a shared descriptor with per-accessory
  input/output handles; it does not add transport channels for other apps.
  [AOSP `UsbManager.java`, `openHandleForAccessory` and
  `AccessoryAutoCloseInputStream`](https://android.googlesource.com/platform/frameworks/base/+/refs/heads/main/core/java/android/hardware/usb/UsbManager.java)
- Sustained work after leaving the app needs an explicit lifecycle design.
  For external-device USB interaction, Android documents foreground service
  type `connectedDevice`; Android 14+ requires the type permission in addition
  to `FOREGROUND_SERVICE`, with USB access among its prerequisites. Start from
  visible user interaction and separately evaluate background-start rules.
  [Foreground service
  types](https://developer.android.com/develop/background-work/services/fgs/service-types#connected-device)
- USB Protection can block a new data connection while locked. Google says an
  existing connection established while unlocked can remain active after
  locking, and OEM behavior varies. Treat unlock/reconnect as recoverable
  connection states, not authentication failure. [Google Android
  Help](https://support.google.com/android/answer/16778864?hl=en)

## Current repository evidence

- The existing [accessory bridge](/home/mobyfab/src/NBTFoundry/manager/docs/accessory-bridge.md)
  is capability `accessory`, bridge 1.19: a per-application host service receives
  six identity fields through HELLO, switches phones and carries their bulk
  pair through `NBT_ACCESSORY_FD`. It suppresses iDrive's competing
  `devc-serusb-aoap` reader while active. This is reusable USB plumbing, not yet
  the manager worker's always-available phone transport.
- [AccessoryService](/home/mobyfab/src/NBTFoundry/manager/src/process/accessory_service.cpp:149)
  starts `AccessoryPort` on HELLO; a subsequent HELLO closes the old links.
  [HostBridge](/home/mobyfab/src/NBTFoundry/manager/src/process/host_bridge_sockets.cpp:86)
  creates that service for a granted app. An independent always-on manager
  owner would contend with these services unless ownership is centralized.
- [AccessoryPort](/home/mobyfab/src/NBTFoundry/manager/include/nbt/usb/accessory_port.hpp:10)
  explicitly allows one instance per process because libusbdi callbacks lack
  a user pointer. [Switch code](/home/mobyfab/src/NBTFoundry/manager/src/usb/accessory_switch.cpp:81)
  already implements 51/52/53 with bounded fields, retries and device exclusions.
- [Transfer code](/home/mobyfab/src/NBTFoundry/manager/src/usb/accessory_transfer.cpp:119)
  accepts writes up to 64 KiB, queues eight 16 KiB reads and adds a zero-length
  transfer when required. For the new phone protocol, start with chunks no
  larger than 16 KiB and a full-size native receive buffer; prove large message
  segmentation separately. The existing IPC frame maximum is not a guarantee
  of phone-side USB read semantics.
- Android Auto's [identity helper](/home/mobyfab/src/NBTFoundry/nf-android-auto/third_party/nbt-aad/milestone-7/src/usb_aoap.hpp:56)
  defaults to manufacturer `Android`, model `Android Auto`, version `2.0.1`.
  Its [managed USB adapter](/home/mobyfab/src/NBTFoundry/nf-android-auto/third_party/nbt-aad/milestone-7/src/usb_managed.cpp:77)
  supplies that identity to the manager bridge and receives raw AA bytes.
  A manager identity/byte protocol cannot simply share this session.
- The mobile [configuration](/home/mobyfab/src/NBTFoundry/mobile-app/app.config.ts:84)
  sets min SDK 29, compile SDK 37, target SDK 36. API 36 stream methods therefore
  need runtime branching for supported older phones. Both
  [AGENTS.md](/home/mobyfab/src/NBTFoundry/mobile-app/AGENTS.md:44) and
  [updates.md](/home/mobyfab/src/NBTFoundry/mobile-app/docs/updates.md:5)
  require a **new store build for native changes**; runtime hashing updates
  automatically. JavaScript updates reaching older builds must capability-check
  this module or raise the oldest supported build.

## Hard blockers, uncertainties and plan implications

1. **Concurrent wired AA and manager transport is unresolved.** Make ownership
   explicit: manager session or AA session, with controlled teardown/handoff.
   A phone reset/re-enumeration can be necessary; seamless identity switching
   is unproven. Do not promise simultaneous operation or reuse AA's identity.
2. **USB/native release work is mandatory.** Budget a native module, attach
   resources, permission/lifecycle handling and a signed store build. Preserve
   Wi-Fi availability on phones without AOA (declare USB optional for distribution
   and feature-check); keep the older module's UI gated.
3. **Hardware support is a release gate.** A data-capable USB host port/cable,
   usable accessory support and successful consent are required. No source
   review proves a particular head unit/phone combination. Desk proof precedes
   the separately approved car test; none was performed here.
4. **Transport contract needs bounded framing and cancellation.** Define message
   size/chunk limits, backpressure, one reader, serialized writers, unplug and
   permission-denial results, timeouts and reconnect state. Test split/coalesced
   frames, 16 KiB boundaries, exact packet multiples and large package traffic.
   Preserve existing pairing/security requirements above this byte transport;
   AOA identity fields and cable presence cannot authorize operations.
5. **Scope ongoing communication.** Foreground interaction is the smallest first
   milestone. If background/screen-off communication is required, plan a native
   service and visible lifecycle, then validate lock, background, process death
   and reconnect on multiple OEMs. This research does not establish background
   auto-start exemptions or OEM power-management compatibility.
