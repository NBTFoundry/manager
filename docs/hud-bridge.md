<!-- SPDX-License-Identifier: MPL-2.0 -->
# Shared cluster and head-up display

Native applications declare `--bridge 1.25 --bridge-optional hud`. The
install review includes **send car commands**. This grants display requests
only. MOST and SOME/IP require their own signed policies. The oldest
supported bridge minor stays unchanged. Health checks and the second
process of a screen app with a background service get no HUD descriptor.

Each user launch gets a nonblocking datagram socket on `NBT_HUD_FD=21`.
Use the SDK's `nbt::app::Hud` and keep normal UI working without the
descriptor or when the renderer advertises zero features. The optional
renderer runs as a separate headless app. Hardware calls happen outside
the GUI, worker and publishing app. Its absence leaves the channel idle.

## Ownership

The host coalesces up to 16 incoming datagrams per poll and updates its
slot at most five times a second. Pause, clear or stop removes the slot.
A record expires 1200 ms after production even if a process dies. Hosts
use checked bridge files in volatile memory, one per app. As with other
bridge records this is cooperative IPC among signed programs on the same
unit. A process with unrestricted filesystem access is outside this model.

A renderer declares **required** `hud` together with signed cluster write
access (KOMBI service B006 or MOST 82/00 or 82/02). Only one renderer host
can claim the output at a time. It publishes the currently usable features.
The host filters requests by these bits and selects a single result every
200 ms. Priority runs from a direct cluster writer, to a map, turn, live
instruments, then text. Equal priorities use ascending app ID for stability.
Older direct writers, including Android Auto, reserve the panel for their
whole run even if they have no active turn. Adding optional `hud` to a
direct writer does not make it a renderer. Use the high-level capability
alone in client apps.

The renderer must defer to factory guidance and forget its own drawing
state on takeover. Sending a cancel then could erase the new owner's route.
Clear on normal expiry and exit when still owner. Actual removal is best
effort after a link failure or an abrupt renderer death. Check handover on
the target car before enabling a profile. No display is selected by default.

## Protocol

`include/nbt/hud_wire.h` defines the complete codec shared with the SDK.
Version 1 has a 113-byte header. All fields are bytes, integers little
endian. The first four bytes are version, kind, detail and reserved zero.
Next come monotonic milliseconds (8), value (4) and a NUL-terminated
UTF-8 label (97). Unused fields and padding must be zero.

| Kind | Direction | Content |
| --- | --- | --- |
| 0 | client to host, host to renderer | Clear |
| 1 | client to host, host to renderer | Single line |
| 2 | client to host, host to renderer | RPM and gear, with explicit missing values |
| 3 | client to host, host to renderer | Turn, distance in metres and road |
| 4 | host to renderer only | Another writer owns the display |
| 5 | renderer to host, host to client | Feature bits for text, instruments, turns and map (1, 2, 4, 8) |
| 6 | client to host, host to renderer | Header plus one 3840-byte map as described in the SDK |

Unknown versions, kinds, flags, bad lengths, malformed text, future and
expired timestamps are rejected. Extend the feature mask and add a new
kind for new payloads. Keep existing encodings stable. App data never
names a car endpoint, method, hardware handle or filesystem location.
