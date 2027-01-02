<!-- SPDX-License-Identifier: MPL-2.0 -->
# Shared cluster and head-up display

Applications declare `--bridge 1.25 --bridge-optional hud`, or bridge
1.26 with `runner` (`nbt-runner` passes the frames on). The
install review includes **send car commands**. This grants display requests
only. MOST and SOME/IP require their own signed policies. The oldest
supported bridge minor stays unchanged. Health checks and the second
process of a screen app with a background service get no HUD descriptor.

Each user launch gets a nonblocking datagram socket on `NBT_HUD_FD=21`.
Use the SDK's `nbt::app::Hud` and keep normal UI working without the
descriptor or when the driver advertises zero features. Manager launches
its own worker executable in a separate display process on demand. The
host restarts a failed or unresponsive process with a delay. A Manager
upgrade or rollback includes the display drivers in the same slot.

## Setup

While parked, open **Settings → Display → HUD / KOMBI**. Leave it off
unless you know the matching layout. For **6WA**, also choose the chassis
under **6WA**. The layout setting only applies to that profile.

| Profile | Native transport | App content |
| --- | --- | --- |
| 6WA (F20, F15, F30) | MOST 82/00 vector terminal | Text, instruments, turn and distance, lines and rectangles |
| 6WB | MOST 82/00 bitmap terminal, 250 × 116 | Instruments, maps and graphics |
| 6WB NBT | MOST 82/02 bitmap terminal, 184 × 89 | Instruments, maps and graphics |
| J29 (Supra), G30 (G-series) | KOMBI B006 over SOME/IP | Text, instruments and guidance |

The profile follows how the head unit reaches the display, not the display's
own option code. On a G-series car (seen on a G30 and a G01) the cluster and
the HUD take guidance over the car's network: choose **G30**, also with the 6WB
cluster. **6WB** and **6WB NBT** are for cars whose HUD terminal is on MOST.

Profiles are experimental. A profile identifies the terminal layout.
It does not detect equipment or change vehicle coding. Where the panel
appears depends on iDrive and the car. Select cluster guidance in iDrive
for in-cluster use where available. There is one shared field. Graphics
use the terminal palette on 6WA. Bitmap rendering can reduce horizontal
detail to keep each transfer within 255 segments. On 6WB, Manager draws
RPM and gear as a picture itself. Each change sends a whole picture, so
the RPM moves in steps of 50. The fewer rows hold dots, the
fewer commands it takes (about 70 ms each on an F36): RPM and gear are small. Only a matching reply
advances the transfer. These drivers do not stream Android Auto video.

With debug logging on, `display:` lines in Manager's log name the HUD
terminals the car lists, what applications send, refusals, missing answers
and completed pictures. They tell why nothing appears. With J29 and G30 they
name each time the cluster's panel appears, goes or is refused.

On J29 and G30 a pause (reverse, a call, an app held) ends the guidance as
iDrive ends its own: states 7, 5 and 0, the empty maneuver list, then the
destination taken back. A new one starts with the destination. Clusters
answered a guidance that began after states 5 and 0 alone, but showed nothing.

## Ownership

The host coalesces up to 16 incoming datagrams per poll and updates its
slot at most five times a second. Pause, clear or stop removes the slot.
A record expires 1200 ms after production even if a process dies. Hosts
use checked bridge files in volatile memory, one per app. As with other
bridge records this is cooperative IPC among signed programs on the same
unit. A process with unrestricted filesystem access is outside this model.

The queue holds one replaceable item per publisher. Each poll filters
unsupported requests. From highest to lowest, priority is turns, maps,
instruments, then custom graphics and text together. Equal priorities
rotate in app ID order at four-second intervals. A higher priority or
expiry ends a slice early. An active higher priority can keep the panel
for its full duration. An app cannot assign its own priority. The queue
never replays superseded frames.

Direct cluster writers (KOMBI B006 or MOST 82/00 or 82/02), such as
Android Auto, receive no shared socket. They have the surface while they
draw on it (`process/cluster_turn.hpp`):

- **Begin:** their first drawing. If the display process has a picture on
  the car, the command waits until that is off, one second at most.
- **End:** one second after they take their panel off (MOST 204 on a panel,
  B006 guidance state 0), five minutes after their last command otherwise,
  or when they stop.
- Until then the display process's bus messages are kept from them: they
  would look like iDrive's own navigation.

A single host supervises the display process. It waits for explicit idle
navigation status from iDrive. When iDrive takes over, it forgets its
drawing state without clearing iDrive's route.
Clearing on normal expiry and exit is best effort after connection loss
or a process crash. Verify takeover, cancellation, battery cycling and
terminal placement on each vehicle before relying on output.

## Protocol

`include/nbt/hud_wire.h` defines the complete codec shared with the SDK.
Version 1 has a 113-byte header. All fields are bytes, integers little
endian. The first four bytes are version, kind, detail and reserved zero.
Next come monotonic milliseconds (8), value (4) and a NUL-terminated
UTF-8 label (97) or packed drawing data for kind 7. Unused fields and padding must be zero.

| Kind | Direction | Content |
| --- | --- | --- |
| 0 | client to host, host to renderer | Clear |
| 1 | client to host, host to renderer | Single line |
| 2 | client to host, host to renderer | RPM and gear, with explicit missing values |
| 3 | client to host, host to renderer | Turn, distance in metres and road |
| 4 | host to renderer only | Another writer owns the display |
| 5 | renderer to host, host to client | Feature bits for text, instruments, turns, map and graphics (1, 2, 4, 8, 16) |
| 6 | client to host, host to renderer | Header plus one 3840-byte map as described in the SDK |
| 7 | client to host, host to renderer | 1–16 commands in the label field. Detail holds the count. Each command is six bytes, x0, y0, x1, y1, color index 0–3, operation 0 for line or 1 for filled rectangle. Same coordinates as maps. |

Unknown versions, kinds, flags, bad lengths, malformed text, future and
expired timestamps are rejected. Extend the feature mask and add a new
kind for new payloads. Keep existing encodings stable. App data never
names a car endpoint, method, hardware handle or filesystem location.
