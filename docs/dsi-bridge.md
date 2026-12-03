<!-- SPDX-License-Identifier: MPL-2.0 -->
# iDrive services over DSI (capability `dsi`, bridge 1.19)

An application uses iDrive's own services (Bluetooth, the speech scenario
and others) as a DSI client held by its host: only the requests and
notifications the signed policy names reach iDrive. Built for Android Auto's
wireless start (an SPP service record on the car's Bluetooth), open to any
application.

## Declaration

`--bridge 1.19 --bridge-optional dsi --bridge-dsi <policy>`:

    <role>.<interface>:<major>.<minor>:<requests>:<notifications>[,...]

- 1-6 rules, names in byte order, each once; at most 320 characters
  (`include/nbt/dsi_policy.h`).
- Role and interface: 1-40 letters, digits or `_`. Not
  `MOSTSubSystem.DSYSMOSTServer`: capability `most` has it.
- Version: what the host's client asks for, each part below 256.
- Requests and notifications: `-`, or up to 8 items joined by `+`, each a
  lowercase hex id without leading zeros or a range `2e-2f`, ascending and
  apart.
- Shown to the driver as "send car commands" and "MOST bus"
  ([permissions.md](permissions.md)).
- Example (Android Auto: Bluetooth GAP and the speech scenario):
  `BSS_GAP.SGBluetoothGap:35.0:13+18+2e-2f:80000000-80000001+80000007-8000000b,Nuance_ATP_Audio_Service.DSCPSpeechHandsfreeAudio:1.0:3-4:-`.

## Channel

A user launch gets `NBT_DSI_FD=15`, a datagram socket
(`include/nbt/dsi_wire.h`). Each datagram: version 1, kind, client (0-7),
argument, then its payload; numbers big-endian.

| Kind | From | Payload |
| --- | --- | --- |
| `01` OPEN | app | `<role>.<interface>` |
| `02` REQUEST | app | id (u32), then the request's bytes |
| `03` NOTIFY | app | id (u32) of the notification to ask for |
| `04` CLOSE | app | none |
| `81` OPENED | manager | argument 0, or why not |
| `82` ATTACHED | manager | none: the service is there (after OPENED, and after each DETACHED) |
| `83` DETACHED | manager | none |
| `84` DATA | manager | type, id, sequence (u32 each), then the message's bytes |
| `85` REFUSED | manager | argument why; the id, or nothing for a malformed datagram |

Reasons: 1 not declared, 2 unavailable (no client here, or not attached),
3 busy (the client or the service is open already), 4 malformed, 5 request
not allowed, 6 notification not allowed, 7 client not open.

## Rules

- **One client per service** in the host process, started at the first OPEN
  with the policy's version and kept until the host ends: the library calls
  it back for as long as the process runs. An application's CLOSE only stops
  what reaches it.
- **Sent:** requests and notifications the policy allows, at most 8192 bytes,
  while attached; anything else is answered REFUSED and goes nowhere.
- **Received:** everything the service sends the client, as it is (its
  responses and the notifications asked for). Never waits: a message the
  application's queue has no room for is dropped and counted in the log.
- **After the end:** what the application sent before it ended still goes out
  (a last deregistration).
- **Log:** starts and refusals in the debug log, 40 lines per run.
- **SDK:** `nbt::app::Dsi` (`nbt/app/dsi.hpp`).
