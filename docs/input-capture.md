<!-- SPDX-License-Identifier: MPL-2.0 -->
# Input capture

While the manager or one of its applications is on the panel, iDrive
(`HmiMain3D`) must not act on the iDrive controller: every knob turn, push, tilt
and hard key must reach the manager only, without duplicates
([controller-input.md](controller-input.md)). A small preload library, the
**capture shim** `libnbt-capture.so`, sits in front of iDrive's DSI callback and
holds those MOST messages back while the manager says so.

```mermaid
flowchart LR
  MOST["DSYSMOSTServer<br/>(MOST over DSI)"] --> DSI["DSIClientRun<br/>in HmiMain3D"]
  DSI -->|"DSIClientDataResponse"| SHIM["capture shim<br/>libnbt-capture.so"]
  SHIM -->|"forward"| IDRIVE["iDrive's MOST handler"]
  SHIM -.->|"hold (knob, keys, favourites)"| DROP["held"]
  GUI["Manager GUI"] -->|"control record + heartbeat<br/>/dev/shmem"| SHIM
  SHIM -->|"diagnostic ring"| PLUGIN["iDrive plugin<br/>→ debug log"]
  MOST --> MGR["Manager's own MOST client<br/>(input for the manager and apps)"]
```

The manager and its applications read the controller through the manager's own
MOST client, never through iDrive, so they are unaffected by what the shim holds.

## Why a preload shim

- **A second MOST client** (request 0x1) does not take input away: both the
  manager's client and iDrive receive every MOST input message.
- **Wrapping iDrive's start** does not help: HmiMain3D connects to
  `DSYSMOSTServer` over DSI itself rather than inheriting input from a parent.
- **Suspending HmiMain3D** (`SIGSTOP`, stopping its main loop) makes its peers miss
  their heartbeats; the watchdog resets iDrive within about 20 s.
- **`CRemoteControlService`** (`libhmiremoting.so`) injects `rotary` and `button`
  events into iDrive (`hmiplugin::getTCDevCCS35up()`); it does not intercept the
  physical controller.

## The hook

Firmware NBTevo_Y21432J:

| File | SHA-256 |
| --- | --- |
| `sys/lib/libsys_dsi_base.gpp.so.4` | `6a25bdb99fdfabccf5a8189c1fc21b5f74083229d8db179110357f64300871ed` |
| `sys/lib/libsys_dsi_colibry.gpp.so.8` | `f559c5c1455ed62e376ec72fdb77d5211b748bc9167f9c6866083db1515d19b4` |
| `hmi/ID5/bin/HmiMain3D` | `f397906974addd57c946dfd04243477506560893f3ea405e81b4369ce7a47df5` |

**`DSIClientDataResponse`** (`libsys_dsi_base.gpp.so.4`, `0x3d20`):
`void DSIClientDataResponse(void *client, void *stream)`.

- `DSIClientRun` (`0x47cc`), for command 8, replies to the QNX message first
  (`MsgReply`) and then calls `DSIClientDataResponse` through the PLT (no
  `-Bsymbolic`), so a preloaded definition takes the call.
- It has no consistent return value and `DSIClientRun` ignores it. The shim must
  therefore always reach the real function for anything it forwards: it resolves it
  with `dlsym(RTLD_NEXT)` and falls back to `dlopen("libsys_dsi_base.gpp.so.4",
  RTLD_NOLOAD | RTLD_LAZY)`, with a self-address check and a re-entrancy guard.
- After it returns, `DSIClientRun` loops to `DSIReceive` → `DSITimedReceive`, which
  calls `DSIClose(stream)` before the next message. Returning early holds a message
  cleanly: nothing is left unreplied and no buffer leaks.

**The stream** (`DSIOpen`, a zeroed 64-byte struct): `+0x00` capacity, `+0x04`
bytes populated, `+0x08` channel, `+0x0c` read position, `+0x10` buffer, `+0x14`
error flag, `+0x18..+0x34` QNX message metadata and chunk flags. The shim peeks
only when the error flag is clear, the buffer is set and
`0 <= read_pos <= populated <= capacity`, reads at most `populated - read_pos`
bytes, and changes neither the read position nor the buffer.

**The 16-byte DSI header** that `DSIClientDataResponse` reads first: `+0x04`
result/command code (`0`, `0x201`, `0x204`, `0x205`); `+0x08` information id
(`0x80000001` selects `InformationProcessMessage`); `+0x0c` request token. The
MOST message follows at `read_pos + 16` in the layout `src/most/codec.cpp` decodes
(destination, source, FBlock, instance, function, op, data).

**Process and client.** HmiMain3D is process 17 in `starter.cfg`
(`/opt/hmi/bin/zipped/HmiMain3D`, `-c=DSI,MOSTSubSystem ...`). Its MOST client is
named `MOSTSubSystem.DSYSMOSTServer` at `client+0x20` (formatted by
`DSIClientInit`), DSYSMOSTServer 4.5. A client struct is re-registered unchanged on
a server disconnect, but `DSIClientFree` clears it and the memory may be reused for
another service, so the shim checks the name on every call rather than caching a
pointer. The shim acts only inside HmiMain3D: QNX 6.5 has no
`/proc/self/exefile` and `__progname` follows `argv[0]`, so it asks
`devctl(DCMD_PROC_MAPDEBUG_BASE)` on `/proc/self/as` for the executable's path.
The manager's GUI uses the C++ colibry path (`CDSIClient::handleDataResponse`),
which never calls `DSIClientDataResponse`; children of iDrive get the shim
stripped from their `LD_PRELOAD` anyway.

**Segmentation.** DSI chunks are reassembled in `DSITimedReceive` before the
callback runs, and iDrive dispatches each MOST message to `CDevCCS35up` /
`CHmiCCSController` directly; controller functions arrive as single messages.
Anything unexpected is forwarded unchanged.

## QNX 6.5's loader

On QNX 6.5 (`ldqnx.so.2`):

| Case | Result |
| --- | --- |
| A preloaded library defining a symbol another library calls through its PLT | The preload takes the call; `dlsym(RTLD_NEXT)` finds the next definition |
| Several preloads | Constructors run right to left; the `RTLD_NEXT` chain runs left to right |
| An empty entry in `LD_PRELOAD` (`::`, a leading or trailing `:`) | The program stops before `main` (`Could not preload library`) |
| A missing, unreadable or malformed preload, or one with a missing `DT_NEEDED` | The program stops before `main` |
| An unresolved symbol, lazy binding | The program starts and aborts at the first call |
| An unresolved symbol with `LD_BIND_NOW=1`, or an unresolved data symbol | The program stops before `main` |
| `dlopen(..., RTLD_NOLOAD \| RTLD_LAZY)` of a loaded library | Returns the existing handle without a second load |
| A library opened `RTLD_LOCAL` calling its own function | Not interposed (HmiMain3D links `libsys_dsi_base` through `DT_NEEDED`, so it is) |
| A spawned child | Inherits `LD_PRELOAD` unless it is stripped; stripping one entry keeps the rest in order |
| Concurrent first calls | `pthread_once` serializes the resolution |

So a bad shim stops iDrive before `main`. That is why every shim is load-tested and
tested live before iDrive is told to load it, why the shim and the file that names
it live side by side, and why removal restores `starter.cfg` before deleting the
shim ([hmi-restart.md](hmi-restart.md), [install-flow.md](install-flow.md)).

## What is held

While the GUI's control record says *on* (the manager's or an application's
surface on the panel, a fresh heartbeat, a live GUI process), the active build
(`-DNBT_CAPTURE_OBSERVER=0`, the car build) holds, presses and releases alike:

- FBlock 0xE5, the iDrive controller: 0xC46 (knob, push, tilt), 0xC47 and 0xC4F
  (hard keys) on the CCS35up instance, 0xC10 and 0xC20 on the older controller's;
- FBlock 0x15 function 0xC02, the favourite keys, on any instance (a favourite
  key's release reaching iDrive would run the stored favourite). Not for an
  application that declares `number-keys`: a whole press then goes to iDrive
  ([app-bridge.md](app-bridge.md#number-keys)).

A number key's record in the diagnostic ring (forwarded or held) names the key
furthest down and its state in its detail byte, `(key 1 to 8) << 4 | state` (1
touched, 2 pressed, 0 all up); the debug log shows it (`... fkt=0x0c02 ... key 3
pressed`).

**Keys that reach iDrive** (capture off, a number key left to it, or an
application holding iDrive itself) leave a native-key record whose detail says
what the key means for the driver's intent (`nbt_capture_native_key`,
`NBT_CAPTURE_NATIVE_*` in `nbt/capture/protocol.h`): 2 MENU or a mode key pressed
(a hard key slot that is neither BACK nor OPTION, in the layout the plugin gave
for the BACK keep, the default slots before), 3 a number key pressed, 4 the
centre stack's AM/FM or MODE (payload unknown: press and release alike), 1
anything else (push, tilt, BACK, OPTION, releases, a finger on a number key,
eject, skip), 0 from a shim older than this. The plugin reads them for an
application's return after a call or a camera
([controller-input.md](controller-input.md), "Coming back after an
interruption") and for the manager shown without a hold ("Phone opening").

`nbt_capture_classify_bytes` and `is_input_message` decide. Volume is never held:
AudioMaster 0x20 (0xC08), the centre stack's volume button 0xC01 and the rear
volume functions are not candidates. The observer build forwards everything and
only records what it would hold.

**The centre stack's functions** (FBlock 0x15, the `CPxyCECenterStack` proxy,
factory instance 0x0C): 0xC01 `CAudioVolumeButtonCS`, 0xC02
`CFunctionalBookmarkButtons` (eight one-byte key states, op 0x0C), 0xC03
`CPushButtonAmFmTP`, 0xC04 `CPushButtonAudio`, 0xC05 `CPushButtonEject`, 0xC06
`CPushButtonMode`, 0xC07 `CPushButtonSkip`.

## The media connection

With Native audio on `media`, applications' sound uses the audio connection
0x1d0, an entertainment source (`head-unit-interfaces.md`). iDrive follows
ConnectionMaster's table of built connections and, at a new entertainment
source, switches to that source's own screen: the application fell back
behind iDrive a second after its start (car, 0.5.1, 2026-11-27). The shim
keeps that one connection out of the table iDrive reads, whether capture is
on or not (a service plays with the manager closed). A start of iDrive
without the shim (`hmi-restart.md`) has nothing to keep it out: a launch then
gets the interrupt input, as with the setting off, unless the application
holds iDrive itself (`hold`; `src/process/bridge_environment.cpp`):

- **The note.** `/dev/shmem/nbt-audio-route`, `NBTROUTE1 <pid> <connection,
  hex>`, written before the connection is built by whoever builds it (the
  SDK's audio route in the mixer, told by `NBT_AUDIO_ROUTE_NOTE`) and removed
  after its release. The shim reads it at each table message, with the checks
  of its other files; a note whose process no longer exists counts for nothing.
- **The table.** ConnectionMaster (FBlock 0x03) function 0xC03
  `HighSyncConnectionTableExt`, status: two position bytes, then rows of a
  connection id (big-endian) and one byte, 20 at most
  (`include/nbt/capture/route.h`). The whole table (position 0): the rows of
  the noted connection are taken out in place and the MOST data length
  shortened; iDrive then reads the table as it was before. That row sent
  alone (position > 0): held. Anything else is forwarded untouched. This is
  the one message the shim changes.
- **The driver's source stays.** The noted connection takes the place of the
  driver's music in the table (`0x1d0 took the place of 0xc7`), and its
  holder builds that one again at the end. Told of either, iDrive counts a
  new entertainment source and switches to its screen (car, 0.31.2: the
  manager closed half a second after `0xc7 ... built again`, each time a
  game's sound ended). While the note holds, iDrive keeps reading the
  driver's source as playing (`nbt_capture_table_tell`): a table in which it
  only left for the noted connection is held back, and in any other the noted
  row names the driver's source. The driver's choice of another source is
  forwarded. The holder keeps its note until the table shows the source built
  again.
- **Guidance and calls come and go.** A navigation prompt (`0x58`), a call, an
  announcement (`nbt_capture_conn_interrupts`) is heard over the music and
  never takes its place: iDrive reads each begin and each end. Until 0.55.1 the
  end was held back like the driver's source: iDrive read the first prompt as
  speaking for as long as Android Auto played, and saw no later one begin
  (user, 24 Dec: the volume cannot be set during Waze's guidance). The capture
  self test plays that sequence through the shim.
- **The table as it is.** Each whole table that differs from the last is
  written, hidden rows included, to `/dev/shmem/nbt-audio-table`:
  `NBTTABLE1[ <connection, hex>]...` and the line's end (one write, then the
  rest cut). Whoever builds the connection (the SDK's audio route, told by
  `NBT_AUDIO_TABLE`) reads which connection its own took the place of, the
  driver's music, and builds that one again when it releases its own: iDrive
  never builds again a source another build removed (car, 2 Dec: Bluetooth
  audio stayed off after an application's sound).
- **iDrive's own use** of that connection (BMW's online radio) is untouched
  while no note names it.
- The diagnostic ring records each one (`audio connection hidden`, detail 1
  rewritten, 2 held, 3 a whole table held); the observer build records and changes nothing.
- Android Auto plays through the mixer, so its sound is noted like any
  application's.

## A key for iDrive

iDrive keeps its welcome screen (context 1171) until it gets a key, and
Bluetooth waits for that (car, 0.19.0: the phone opened the manager over it,
iDrive stayed there the whole session; a MENU press after closing the manager
let both go on). When a phone's opening shows the manager over that screen,
the plugin asks the shim for one MENU press (`nbt/capture/key.h`,
`plugin/hmi_key.cpp`), as the driver would:

- The plugin finds `nbt_capture_press_key(instance, slot)` with
  `dlsym(RTLD_DEFAULT, ...)`: the shim is preloaded into iDrive, the plugin
  loaded into it later (QNX 6.5 SP1 VM: found with the shim preloaded, absent
  without). The knob's instance and its MENU slot come from
  `manager/controller.conf` (03 and 0 by default). An older shim, or none, has
  no such symbol: iDrive stays on its welcome screen until restarted with the
  new one.
- The shim hands the key over on iDrive's DSI thread, after the next message
  for iDrive's MOST client: a copy of that message's stream (complete and
  already answered) reading the key's bytes, given to the real
  `DSIClientDataResponse`. The press goes as 0xC47 then 0xC4F (knob instance,
  status, the slot's byte 1; 0xC4F's eighth byte 0x07), as the controller
  sends them; the release likewise 100 ms or more later.
- The envelope (DSI header and MOST header, addresses included) is the
  controller's own once one of its 0xC46/0xC47/0xC4F messages went by, else
  the last status message of another FBlock. A request with neither within 3 s
  is dropped.
- Diagnostics kind 9 (`key for iDrive`): pressed in another FBlock's envelope
  (1) or the controller's (2), released (3), dropped (4). The observer build
  refuses requests.

iDrive then goes on to its menu under the manager; the plugin takes that screen
as the one to watch (`nbt/gui/phone_show.hpp`), so BACK from the manager shows
iDrive's menu, not the welcome screen.

## BACK and OPTION while an application holds iDrive

An application that holds iDrive (bridge `hold`) has the controller's keys
from the manager (`controller`), and iDrive got them too: BACK took it off the
blank state, and a long BACK opened its own bar over the application (car,
0.23.0); OPTION opened iDrive's options panel under the application's picture,
and the knob then drove that hidden panel until a second OPTION closed it (car,
Android Auto 0.10.3). So while an application holds, the shim keeps BACK and
OPTION from iDrive (`nbt/capture/back.h`, `src/capture/shim_back.c`,
`plugin/hmi_key.cpp`):

- The plugin renews the keep at each poll (each second) through
  `nbt_capture_keep_keys(keep, layout, &up_ms)`, found as the key above; a keep
  not renewed within 3 s ends. The layout (the knob's and the older
  controller's instances, BACK and OPTION slots) comes from
  `manager/controller.conf`; OPTION is the first slot that is neither MENU nor
  BACK. A shim older than 0.40.2 has only `nbt_capture_keep_back` (BACK alone,
  which the new shim keeps for an older plugin).
- While the manager does not capture, a BACK or OPTION press is held from
  iDrive (the knob's 0xC47/0xC4F with the key's byte set, the older
  controller's 0xC20 event), and so is the rest of that press after the keep
  ends. The knob's release goes through: it is the whole key state, with the
  key up as iDrive last saw it. The older controller's release, an event of its
  own, is held. A press whose release never came is let go after 30 s.
- The call answers whether a kept BACK is down and when the last one was let
  go. When the application releases its hold with BACK down, or up for at most
  2.5 s, the plugin keeps iDrive on the blank state and opens the manager once
  BACK is up, at most 5 s later (`application hold <app>: let go with BACK
  down; the manager opens in its place`; `HeldBack`, `plugin/app_hold_poll.cpp`).
- Shown over iDrive's own screen (iDrive has not answered the hold, or refuses
  it), the application's knob would move iDrive's focus behind it: the plugin then renews
  `nbt_capture_keep_knob(keep)` too, and turns, pushes and tilts stay from
  iDrive (kind 3, held). MENU, the mode keys and the number keys still go to
  it. An older shim, before iDrive's next start, has no such call: iDrive gets
  the knob too.
- Diagnostics kinds 10 (`BACK kept from iDrive`) and 13 (`OPTION kept from
  iDrive`): a press held (1), its release held or let through (3). The
  observer build keeps nothing; an older shim keeps BACK alone (`OPTION goes on
  to iDrive` in the debug log) or nothing: the new one acts from iDrive's next
  start.

## Control record, watchdog and escape

- The GUI writes a control record and a heartbeat in `/dev/shmem`, with the same
  owner, mode and inode checks as its other shared files; the shim caches it for
  at most 100 ms and checks liveness on every message.
- **Watchdog:** a record older than 1.5 s, or one naming a GUI process that no
  longer exists (`kill(pid, 0)`), releases capture. The shim refuses any record
  that asks for more than 1.5 s (`NBT_CAPTURE_MAX_WATCHDOG_MS`), during
  installations too.
- **Escape:** BACK held for 5 s releases capture for the rest of that capture
  generation (the GUI also stops the application and exits; during an
  installation the GUI keeps installing, but the shim's escape still applies).
  A BACK hold is dropped whenever a message arrives with capture off and when the
  generation changes, so a BACK pressed during one capture and released outside it
  cannot trigger the escape at the next.

## Effects in iDrive

- **Rotary counter.** iDrive keeps the last knob position and turns by
  `abs(current - previous)` (`CHmiCCSController::onCCSRotaryEncoder`). Detents
  turned while captured are never seen, so iDrive's first turn after the manager
  closes moves by that many.
- **Retained keys.** iDrive keeps a pressed-state per key and drops unexpected
  transitions. A key pressed before capture and released during it stays pressed
  in iDrive until pressed again.
- **Controller health.** iDrive's consistency checks (`checkCcsNotifications`,
  `onConsistencyTimerElapsed`) look at MOST notification registration and re-send
  the rotary configuration when it is missing; they do not fault on input
  inactivity.

## Packaging and install-time tests

The shim ships in releases as component 9 (`capture_lib`), C99, libc
only, exporting exactly `DSIClientDataResponse`, `nbt_capture_selftest_begin` and
`nbt_capture_press_key` (`qnx-check` checks it). `make qnx-capture` builds it.

1. **Load test** (`src/storage/capture_probe.cpp`). The installed launcher's
   `--capabilities` runs in HmiMain3D's environment as `starter.cfg` gives it
   (`MALLOC_ARENA_SIZE`, `GRAPHICS_ROOT`, `LD_LIBRARY_PATH`;
   `src/storage/starter_env.cpp`): alone, then with a copy of the shim after
   iDrive's own preload list, in iDrive's order, with `LD_BIND_NOW=1`. If BMW's
   list cannot bind every symbol outside HmiMain3D, the list loads lazily and the
   shim alone with everything bound; if the list does not load at all, the shim
   alone. Every run must exit 0 within 5 s, or the install stops before anything on
   `/fs/sda0` changes: "capture shim refused, nothing changed: <reason>". This
   catches whatever stops a program before `main`.
2. **Live test** (`src/launcher/capture_selftest.cpp`). The launcher loads the shim
   with `dlopen` and calls `nbt_capture_selftest_begin`, which points the shim's
   control, heartbeat and diagnostic files at private files in `/dev/shmem`, its
   clock at the test's and its forward target at a counter (refused inside
   HmiMain3D). With the GUI's own writers and MOST messages built as the MOST
   client sends them, it checks: capture off (forwarded); on with a fresh heartbeat
   (knob, BACK and a favourite key held by the active build, recorded by the
   observer build); another client (forwarded, not recorded); a heartbeat 1.5 s
   old (forwarded); switched off (forwarded); BACK held 5 s (the escape, then
   forwarded for that generation); BACK pressed captured and released uncaptured,
   then a new capture (still held); a GUI that no longer exists (forwarded). Any
   difference refuses the shim with the failed step; a pass logs "live test OK
   observer" or "active". Then the connection table: without a note
   (forwarded whole); with a note of the test's own process (forwarded without
   the noted row by the active build, whole and recorded by the observer; the
   row alone held); with a note of a process that no longer exists and with
   the note removed (whole).

A refused shim does not stop the rest of an update: the launcher and plugin are
still replaced, and the launcher names the reason to the installer
(`NBT_REFRESH_CAPTURE_REFUSED`). If the shim cannot find the real
`DSIClientDataResponse` it forwards nothing and records it, and the plugin logs
`capture shim: real DSIClientDataResponse not found`.

## Diagnostics

The shim keeps a lock-free ring of its last decisions in shared memory, drained by
the iDrive plugin into the debug log. Each record carries its kind (forwarded,
held, escape, BACK hold dropped and so on), the FBlock (`fblock=0x15` for a
favourite key), the capture generation and a detail byte; an escape records how
long BACK was held. Whenever the debug log moves to a new file (switched on, off
and on, rotated), the plugin logs `capture shim active` and replays the ring as
`capture diag (earlier)`, so every fetched log starts with the shim's state and its
last 32 decisions.

The GUI reads the ring once a second while capture is wanted (`CaptureWatch`) and
shows a line on the manager's list when the keys reach iDrive too: `iDrive gets
the keys too (BACK held 5 s)`, `(shim not blocking)` or `(shim not loaded)`, logged
as `capture: controller keys ...` when it changes. **Settings → Status**
(`src/gui/status_page.cpp`) shows the same, `Keys: kept from iDrive` included.
A unit with no shim (the NBT, no `starter.cfg`) has neither the line nor the
`Keys:` row: nothing there to watch ([original-nbt.md](original-nbt.md#capture-shim)).
