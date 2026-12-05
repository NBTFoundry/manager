<!-- SPDX-License-Identifier: MPL-2.0 -->
# iDrive's favourites bar (capability `capture`, bridge 1.22)

For the application that holds the panel (`panel`, [app-bridge.md](app-bridge.md#panel)):
copies of iDrive's favourites bar, to show its labels over the
application's picture while the driver touches the favourite buttons, and
the panel's bar surface (1283) shown or hidden. The application never runs
LayerManagerControl. Built for Android Auto's favourites strip.

## Declaration

`--bridge 1.22 --bridge-optional hold,panel,capture`. No policy: the copy is
always the favourites bar's band, the top 64 of every 540 rows of iDrive's
surface 256 (rounded; 57 rows on a 480-row panel, 85 on 720). Shown to the
driver as "car data" ([permissions.md](permissions.md)).

## Channel

`NBT_CAPTURE_FD=20`: 4-byte datagrams (`include/nbt/capture_wire.h`, the
SDK's `nbt::app::Capture`): version 1, kind, argument, 0.

| Application | Host's answer |
| --- | --- |
| `01` COPY | `81` COPIED: argument 0 OK with the copy as the datagram's descriptor (SCM_RIGHTS); 1 UNAVAILABLE (no panel, or LayerManager gave no copy) |
| `02` BAR: argument 1 show, 0 hide | `82` BAR_SET: 0 OK; 1 UNAVAILABLE (no panel, or no window on the bar); 2 FAILED (LayerManager refused) |
| anything else | `81` with 3 MALFORMED |

The copy is a read-only file: a panel-sized BMP as LayerManager writes it,
the band's rows as iDrive drew them, every other row zero. The descriptor
is the application's to read and close; the host keeps nothing.

## Host

- Only while its application holds the panel (byte 1 of
  `state/manager/surface.lock`); otherwise UNAVAILABLE.
- COPY: `LayerManagerControl dump surface 256 to /dev/shmem/nbt-capture-<pid>.bmp`,
  read and unlinked at once; the band kept in a new unlinked file, passed
  read-only. Logged once per run, failures each time.
- BAR: the bar's source and destination regions set to the panel whenever a
  new window is bound to it, then its visibility. Hidden when the
  application ends. Its place in the render order stays the composer's
  (`peek`).

## Tests

`tests/test_app_host.py` (`capture`, the fake LayerManager's dump);
`tests/test_bridge.cpp`; fuzz targets `capture-wire`, `capture-band`.
