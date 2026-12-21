<!-- SPDX-License-Identifier: MPL-2.0 -->
# Bluetooth serial links (capability `spp`, bridge 1.21)

An application lists and opens the head unit's Bluetooth serial links
(`/dev/btspp0-7`, one per open SPP connection) through its host and gets the
open link's descriptor. Built for Android Auto's wireless start (the RFCOMM
handshake), open to any application. The SPP service record itself comes
from `dsi` ([dsi-bridge.md](dsi-bridge.md)).

## Declaration

`--bridge 1.21 --bridge-optional spp` (or `--bridge-uses`). No policy.
Shown to the driver as "phone network" ([permissions.md](permissions.md)).

## Channel

`NBT_SPP_FD=18`: 4-byte datagrams (`include/nbt/spp_wire.h`, the SDK's
`nbt::app::Spp`): version 1, kind, node, argument.

| Application | Host's answer |
| --- | --- |
| `01` LIST | `81` NODES: argument, bit n set when `/dev/btsppn` exists |
| `02` OPEN: node 0-7 | `82` OPENED: node, argument 0 OK with the link as the datagram's descriptor (SCM_RIGHTS); 1 ABSENT, 2 FAILED (logged with errno), 3 MALFORMED |

The descriptor is the application's: read, write and close it as the
device's own. The host keeps no copy.

## Host

- Only character devices open (`O_RDWR | O_NOCTTY`).
- Each open is logged with its node.
- On Evo, Connectivity pre-allocates `ExtBox1-4` (`/dev/btspp0-3`). On the
  original NBT (`qnx6.5-x86`), nodes `/dev/btspp0-3` are created dynamically by
  the host's `BSS_GAP.ServiceConnect("BtCtrl", "btsppN", ...)` for
  app-registered SPP service names ([dsi-bridge.md](dsi-bridge.md)). Physical
  head-unit validation is still pending.

## Tests

`tests/test_app_host.py` (`spp`, a regular file under `NBT_TEST_SPP_DIR`);
`tests/test_bridge.cpp`; fuzz target `spp-wire`. Descriptor passing on QNX
6.5: [bench-checklist.md](bench-checklist.md).
