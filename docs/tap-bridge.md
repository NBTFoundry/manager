<!-- SPDX-License-Identifier: MPL-2.0 -->
# Copies of the car's UDP datagrams (capability `tap`, bridge 1.21)

An application gets copies of the UDP datagrams its signed policy names as
they reach the head unit's interfaces. The head unit still gets each one;
nothing is ever sent. Built for Android Auto's gesture camera (UDP 30567 on
`vlan73`), open to any application.

## Declaration

`--bridge 1.21 --bridge-optional tap --bridge-tap <policy>`:

    udp:<port>@<interface>[,...]

- 1-4 distinct rules, at most 96 characters (`include/nbt/tap_policy.h`).
- Port 1-65535, canonical decimal; interface 1-15 of `[a-z][a-z0-9]*`.
- Shown to the driver as "MOST bus" (reading the car's traffic,
  [permissions.md](permissions.md)).
- A record or journal with the policy is `NBTSTATE10`/`NBTJ10`: a release
  before 1.21 refuses it rather than drop it.

## Channel

`NBT_TAP_FD=19`: datagrams, host to application only
(`include/nbt/tap_wire.h`, the SDK's `nbt::app::Tap`). Header: version 1,
kind, rule (its index in the policy), argument.

| Kind | Meaning |
| --- | --- |
| `81` STATE | argument 1: copies follow; 0: the interface is missing or cannot be watched. One per rule at start |
| `82` DATAGRAM | source IPv4 address (4), source port (2, big-endian), the UDP payload (at most 1472 bytes) |

A copy the application is too slow to take is dropped; the host logs how
many when it ends.

## Host

- One BPF descriptor per rule on its interface (`/dev/bpf`, else
  `/dev/bpf0-15`), receive only, immediate mode, 32 KiB buffer.
- The kernel filter (`tapFilter`) passes IPv4 UDP to the port, untagged or
  with one VLAN tag, unfragmented or the first fragment; the host parses
  each frame again (`tapDatagram`) before copying it.

## Tests

`tests/test_app_host.py` (`tap`, a UDP socket on 127.0.0.1 under
`NBT_TEST_TAP_UDP=1`); `tests/test_bridge.cpp` (the filter run by a BPF
interpreter against the parse); `tests/test_transaction.py` (records); fuzz
target `tap-wire`.
