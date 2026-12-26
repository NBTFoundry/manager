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
| 6WB | MOST 82/00 bitmap terminal, 250 × 116 | Instruments, maps, graphics and full-colour bitmaps |
| 6WB NBT | MOST 82/02 bitmap terminal, 184 × 89 | Instruments, maps, graphics and full-colour bitmaps |
| J29 (Supra), G30 (G-series) | KOMBI B006 over SOME/IP | Text, instruments and guidance |
| J29, G30 with PiP | B006 guidance, B009 DisplaySink and Screen | Also maps, graphics and full-colour frames in Park and forward gears |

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
the RPM moves in steps of 50. Only a matching reply
advances the transfer. These drivers do not stream Android Auto video.

## PiP on NBT Evo

The standard NBT Evo build includes PiP alongside the MOST and typed
guidance drivers. Install the matching plugin. **HUD / KOMBI defaults to
Off** on a fresh installation. Choosing G30 or J29 enables picture requests
on that profile when the vehicle and display checks pass. The original x86 NBT build
omits PiP because it lacks the Screen backend. An Evo comparison build
can explicitly omit PiP with `KOMBI_OUTPUT=off`.

Use the upstream SDK's `Hud::map` for packed 160 × 96 maps or
`Hud::draw` for a canvas. Check `Hud::features()` regularly. The driver
centres the entire picture with black margins and expands the SDK palette
to the native size. Maps and drawings update at up to five frames per second.
A turn preempts the map and uses the existing guidance driver. Picture
requests carry no navigation direction, road label or trip distance.

### Choosing the PiP destination

**KOMBI selects one display at a time.** On a G30, use the navigation
display setting in iDrive to choose the windshield HUD or the cluster
where available. Manager follows the destination and dimensions offered
by KOMBI over B009. On a Supra J29, PiP stays in the cluster even with
HUD navigation enabled. A HUD-sized request cannot interrupt a native
turn on the J29.

| Profile | DisplaySink selection | Native size | Video format |
| --- | --- | --- | --- |
| G30 | 0, windshield HUD | 277 × 160 | `Hud::Hud277x160` |
| G30 | 1, cluster | 620 × 313 | `Hud::Cluster620x313` |
| Supra J29 | 1, cluster | 460 × 237 | `Hud::Cluster460x237` |

An application can restrict a frame to one of these destinations by
passing its native format to `Hud::video()`. Manager only displays the
frame if the offer matches. Applications cannot switch the car's setting
or show PiP on both displays at once. A change of selection closes the
old session. A fresh request starts discovery again.

Both profiles first check controller 200. J29 only uses an existing
controller. See [the factory evidence and cold-start behavior](pip-evidence.md)
for the HMIEmu results.

### Bench setup

The platform must provide the dedicated source address `160.48.199.120`
and an 800 × 480 secondary Screen output. Each display must already have
a window manager. Manager checks the local address before offering
graphics, then checks the remote sink and Screen on first use.
A failed open temporarily withdraws those features while typed output
remains available.

The emulator runs used simulated vehicle data, loopback transport
and a Screen adapter. On the G30 HUD, stock HMIEmu retained part of the last
image after a blank post. The local emulator with its overlay clear fix
showed a clean stop. Hardware cleanup and placement still need bench testing.

## Full-colour frames

The pinned SDK supports maps and drawings. The C++ example below requires
the separate SDK video extension (wire kinds 8 and 9). Use the same native
`hud` grant. After `hud.init()` succeeds, call `hud.requestVideo()` once.
Check for `Hud::Video` on each update and call `hud.clear()` on stop.
Older Managers ignore the opt-in request.

To follow iDrive, start with `Hud::AutoFit`. Manager centre-crops and
scales a tightly packed 620 × 313 BGRA8 canvas. The first frame starts
discovery. Waiting for a native target before sending it can stall startup.
Once the receiver opens, `hud.videoTarget()` reports the native format.
This example adapts the next frame to the selected display.

```cpp
#include "nbt/app/hud.hpp"
using nbt::app::Hud;

// The app supplies width × height × 4 bytes of tightly packed BGRA8.
const void* render(unsigned width, unsigned height);

bool updatePip(Hud& hud) {
    if (!(hud.features() & Hud::Video)) return false;
    const Hud::Format target = hud.videoTarget();
    switch (target) {
    case Hud::Hud277x160:
        return hud.video(render(277, 160), 277 * 160 * 4, target);
    case Hud::Cluster460x237:
        return hud.video(render(460, 237), 460 * 237 * 4, target);
    case Hud::Cluster620x313:
    case Hud::AutoFit:
        return hud.video(render(620, 313), 620 * 313 * 4, target);
    default:
        return false; // This example handles PiP only.
    }
}
```

For **G30 HUD only**, send `hud.video(pixels, 277 * 160 * 4, Hud::Hud277x160)`
from the first frame. Avoid `AutoFit` for content intended for just one
display. A known mismatch returns `false`. Before discovery, a frame can
queue successfully and still be refused by Manager. A `true` result confirms
queueing only. Video shares map priority and a turn can interrupt it.

### HUD and navigation while driving

The bridge accepts PiP maps, drawings and video, and full-colour 6WB
frames, in Park at zero speed or in a forward gear (CDS 5 through 12).
The stream can start in Drive and continue through stops and gear changes.
Neutral, an unknown gear or a nonzero speed with Park selected does not
permit new frames. The matching plugin must supply fresh speed, gear,
parking and guidance readings after the display process starts. Each
sample expires after three seconds.

An application can stream its own navigation map while driving. If iDrive
reports active guidance, including a CarPlay route, the application yields.
Reverse and active parking sensors also interrupt pictures. Check
`features()` again and send a fresh frame once the display becomes
available. Use moving output for driving information and navigation.
The bridge receives pixels and cannot classify their content.

The display checks the queue roughly every 24 ms
during video, subject to transport and receiver timing. On 6WB a busy
terminal finishes its current transfer before sampling the latest frame.

With debug logging on, `display:` lines in Manager's log name the HUD
terminals the car lists, what applications send, refusals, missing answers
and completed pictures. They tell why nothing appears. With J29 and G30 they
name each time the cluster's panel appears, goes or is refused.

## Stopping and recovering PiP

* **Owned stop.** On Clear, Stop or expiry, the driver blanks a shown
  picture if it can still post and detaches its graphic reference. It then
  sends the same end as typed guidance. State 7 retains the maneuver
  reference, followed by states 5 and 0, the empty list, publish and the
  cleared destination. The next typed session starts with the destination.
  The short stop left some clusters acknowledging invisible RPM and gear.
* **Takeover.** A changed display offer, a direct writer, navigation or
  the parking view revokes the old session. The driver releases its private
  window and connections without sending a blank or a stop to the successor.
  A later empty socket cannot restore ownership.
* **Interrupted end.** Before the first guidance state change, the renderer
  records the target, controller handle and monotonic time in the checked
  volatile `display.pipend` record. A live session refreshes it once per
  second. An unanswered end blocks the next picture or typed guidance.
  Recovery uses a new connection and checks fresh vehicle data, the same
  B009 selection and the saved controller with a read-only resource query.
  Only then can it repeat the unlink and the entire end. It never creates a
  controller or posts a blank during recovery. Retries are spaced by at
  least 600 ms. They do not renew the record, which expires after 30 seconds.
  A takeover, changed selection or rejected handle cancels the retry.

The plugin and display process both accept an unsigned guidance status
or a single `guidanceStatus` property, including spaces between tokens.
Only zero means idle. Missing, stale or malformed vehicle data cannot
authorize a new picture.

## Ownership

The host coalesces ordinary requests at five polls per second. An opted-in
video socket wakes the host on input. Only a complete frame replaces the
app's volatile slot. Pause, clear or stop removes the slot. A record
expires 1200 ms after production even if a process dies. Hosts use
checked bridge files in volatile memory, one per app. As with other
bridge records this is cooperative IPC among signed programs on the same
unit. A process with unrestricted filesystem access is outside this model.

The queue holds one replaceable item per publisher. Each poll filters
unsupported requests. From highest to lowest, priority is turns, maps,
instruments, then custom graphics and text together. Equal priorities
rotate in app ID order at four-second intervals. A higher priority or
expiry ends a slice early. An active higher priority can keep the panel
for its full duration. An app cannot assign its own priority. The queue
never replays superseded frames.

Manager applications with direct cluster access (KOMBI B006, B009 or MOST 82/00 or 82/02) reserve
the surface for their entire session, including Android Auto. They
receive no shared socket. Manager cannot arbitrate independent writers outside the bridge. A single host supervises the display process.
It waits for explicit idle navigation status from iDrive. On takeover
it forgets its drawing state without clearing another owner's route.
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
| 5 | renderer to host, host to client | Feature bits for text, instruments, turns, maps, graphics and video (1, 2, 4, 8, 16, 32). For video the value reports the active format, or zero for auto-fit. |
| 6 | client to host, host to renderer | Header plus one 3840-byte map as described in the SDK |
| 7 | client to host, host to renderer | 1–16 commands in the label field. Detail holds the count. Each command is six bytes, x0, y0, x1, y1, color index 0–3, operation 0 for line or 1 for filled rectangle. Same coordinates as maps. |
| 8 | client to host | One BGRA8 piece. Detail is the format and the value is its byte offset. |
| 9 | client to host | Opt into extended HUD features. No payload. |

Formats 0 through 5 mean auto-fit, 277 × 160, 620 × 313, 460 × 237,
250 × 116 and 184 × 89 respectively. Each datagram carries at most 3840
pixel bytes. The timestamp and format stay constant within a frame.
Offset zero starts a new frame. All other offsets must follow in order.
The last piece must bring the total to exactly width × height × 4 bytes.
The largest allocation for pixels is 776,240 bytes plus one validation
byte. The renderer reads the full record only for the winning publisher.

Unknown versions, kinds, flags, bad lengths, malformed text, future and
expired timestamps are rejected. Extend the feature mask and add a new
kind for new payloads. Keep existing encodings stable. App data never
names a car endpoint, method, hardware handle or filesystem location.
