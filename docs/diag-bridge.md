<!-- SPDX-License-Identifier: MPL-2.0 -->
# Diagnostics bridge

Capability `diag` (bridge 1.8): an application sends UDS requests to the car's
control units through its host, which is the car's one tester on the central
gateway ([engine-diagnostics.md](engine-diagnostics.md)).

## Policy

`bridge-diag=<ecu>:<class>[+<class>...][,<ecu>:...]` in the signed package
(`tools/package.py --bridge-diag`): 1-12 rules (more than 8 from bridge 1.20), ECU addresses as two lowercase
hex digits in ascending order, classes in this order.

| Class | Requests | |
| --- | --- | --- |
| `read` | `01` OBD current data (1.12), `22` read data, `2C 01/02/03` dynamic identifiers, `3E 00` tester present | |
| `codes` | `19` read fault codes; OBD `03`, `07`, `0A` stored, pending and permanent fault codes (1.13) | |
| `mhd-monitor` (1.24) | exactly `2C 88 01`: MHD's monitor block (`6C 88` and its data; a unit without MHD answers `7F 2C`) | |
| `clear` | `14` clear fault codes | the car standing still |
| `control` (1.9) | `2E` write data, `2F` input/output control, `31 01/02/03` routines | the car standing still |
| `mhd-control` (1.27) | exactly MHD+'s live controls: `2F 01 00`-`03` map slot 1 to 4, `2F 03 00`/`01` Max Cooling off/on; `2F 02 00`-`02` exhaust flap OEM/open/closed (answers `6F` and the two bytes) | the car standing still for the map and Max Cooling, with `drive` too; the flap at any speed |
| `drive` (1.9) | lifts "standing still" from `clear` and `control` of the rule | with one of them |

`clear` and `control` allow `10 01/03` (default and extended session), standing
still too unless `drive`. Every other request is refused on the head unit:
security access (`27`), resets (`11`), programming and transfers; `read`
never covers `2C 88 01`, nor `mhd-monitor` anything else; `control` never covers `mhd-control`'s
requests, nor the other way round. Examples:
`12:read+codes+clear` (the engine), `12:read+mhd-monitor` (the engine's data
and an MHD tune's monitor block). The install review lists what a policy
allows as permissions ([permissions.md](permissions.md)).

## Wire

AF_UNIX datagrams on `NBT_DIAG_FD=10` (`include/nbt/diag_wire.h`, copied into
the SDK): one request, one reply, in order. Applications with `runner` declare bridge
1.26: before it, `nbt-runner` passed no diagnostics on.

| | Bytes |
| --- | --- |
| Request | `01`, ECU, id (u16 LE), timeout ms (u16 LE, 0: 2000, at most 10000), UDS (1-1024) |
| Reply | `81`, ECU, id, status, transport (`0` none, `1` HSFZ, `2` MOST), UDS (status 0 only) |

| Status | |
| --- | --- |
| 0 | The control unit's answer, positive or `7F` negative |
| 1 | No answer in time |
| 2 | Not allowed by the policy |
| 3 | No route: no gateway answered; via `2`, the MOST tunnel does not take that unit or request |
| 4 | A clear, control or session while the car is not known to stand still |
| 5 | Busy: another tester held the gateway for 2 s |
| 6 | Malformed request |

## Host

- HSFZ to the address in `/var/opt/hmi/data/ID5/gateway-ip.txt`, which
  other diagnostic tools on the head unit read too (`NBT_DIAG_GATEWAY` in
  tests), else the gateway a search found earlier
  (`state/manager/diag-gateway`, "address:port tester", HSFZ or DoIP), else
  `169.254.21.3:6801`; tester `F4` unless the search found the gateway with
  another. Replies say `via` 1 (the gateway) for both protocols. The gateway's alive checks are answered and "response pending"
  waits up to five times.
- When it does not answer, at most once a minute, the host searches every
  wired link for the gateway and remembers what it finds
  ([engine-diagnostics.md](engine-diagnostics.md), "Finding the gateway").
- A lease: `state/manager/diag.lock` and the loopback lock `127.0.0.1:42861`
  other testers on the head unit hold, held while requests come, released
  150 ms after the last one, or after 1 s when another tester waits.
- A policy with `clear`, `control` or `mhd-control` adds `driving.speedActual` to the car
  data the host asks for and reads it four times a second
  (`include/nbt/diag/standstill.hpp`). Standing still: a 0 the plugin wrote
  (a new sequence) at most 3 s ago, and no other speed read since; a line
  that is no speed in between changes nothing, a 0 left from earlier never
  counts. Otherwise status 4, and the speed line read is logged (at most
  every 10 s). Each clear is logged.
- No gateway (the search found none): the head unit's MOST diagnosis tunnel
  ([engine-diagnostics.md](engine-diagnostics.md)), when the car has one.
  Replies say `via` 2. Requests of at most 64 bytes are attempted (16 known to be
  carried; longer ones, such as a 28-byte headlight routine start, are
  the tunnel's to refuse); one over 64 bytes, or a unit the tunnel refuses,
  gets status 3 via 2 (each unit's refusal logged once).
  "Busy" (31 21: still waiting for a unit's answer the application gave up
  on) is asked again every 200 ms within the request's time, 2 s at least.
  Which units it reaches depends on the car. The gateway is tried again once a
  minute (400 ms) and used as soon as it answers. The host's MOST client
  registers for the tunnel (key `06F0`) for every application granted `diag`,
  and the tunnel shares the lease with the gateway.
