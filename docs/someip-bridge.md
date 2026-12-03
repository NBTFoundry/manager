<!-- SPDX-License-Identifier: MPL-2.0 -->
# SOME/IP to the car's control units (capability `someip`, bridge 1.18)

An application talks SOME/IP to a control unit on the car's Ethernet through
the manager: the host opens each connection and lets out only the requests
the signed policy names. Built for the Supra's instrument cluster (route
guidance arrows, the media list), open to any application.

## Declaration

`--bridge 1.18 --bridge-optional someip --bridge-someip <policy>`:

    <unit>:<service>:<methods>[,...]

- 1-8 rules, ascending by unit then service, each pair once; at most 160
  characters (`include/nbt/someip_policy.h`).
- Units: `kombi`, the KOMBI (instrument cluster) at `160.48.199.96`, TCP
  30502, on the head unit's `vlan73`.
- Service: 4 lowercase hex digits, not `ffff`. Methods: `*` (0000-7fff) or up
  to 8 items joined by `+`, each a method or a range `0002-0004`, ascending
  and apart.
- Known KOMBI services (the Supra; NBT-AAD's notes): `b006` route guidance
  (BMW.IC.Guidance), `b00e` lists (RICServiceList). A G-series car answers
  at `.96` too ([engine-diagnostics.md](engine-diagnostics.md)); its services
  are not known.
- Shown to the driver as "send car commands" ([permissions.md](permissions.md)).
- Example (NBT-AAD's guidance and list): `kombi:b006:0002-0004+0009-000c+000e+0010,kombi:b00e:0001-0005+0007-000b`.

## Channel

A user launch gets `NBT_SOMEIP_FD=14`, a datagram socket
(`include/nbt/someip_wire.h`). Each datagram: version 1, kind, link (0-7),
argument, then its payload.

| Kind | From | Payload |
| --- | --- | --- |
| `01` OPEN | app | the unit's name |
| `02` SEND | app | one whole SOME/IP message; may follow OPEN at once |
| `03` CLOSE | app | none |
| `81` OPENED | manager | argument 0, or why not; an errno (u32 BE) or nothing |
| `82` RECV | manager | one whole message from the unit |
| `83` CLOSED | manager | argument why; an errno or nothing |

Reasons: 1 unit not declared, 2 unreachable, 3 link already open, 4 ended by
the unit, 5 a refused message, 6 malformed, 7 more than 32 KiB waiting.

## Rules

- **Sent:** requests only (type `00` or `01`), protocol 1, return code 0,
  method below 8000, allowed by the policy; at most 8192 bytes per message.
  Anything else is not sent and closes the link (CLOSED 5).
- **Received:** everything the unit sends on that connection, as whole
  messages, in order; magic cookies included.
- **Connect:** 3 s, then OPENED 2 (`ETIMEDOUT`). Each link is its own TCP
  connection: an instance a unit ties to its connection lives with the link.
- **After the end:** what the application sent before it ended still goes out
  for up to a second (a last message from a signal handler).
- **Log:** link events and refusals in the debug log, 40 lines per run.
- **SDK:** `nbt::app::Someip` (`nbt/app/someip.hpp`) makes each link a
  stream socket that behaves like the TCP connection.
