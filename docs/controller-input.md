<!-- SPDX-License-Identifier: MPL-2.0 -->
# iDrive controller input

The manager GUI reads the iDrive controller directly from the MOST bus. An
iDrive PluginApp does not receive knob turns or pushes; it receives only
selection actions and state focus changes. The manager therefore registers its
own MOST client and does not route input through the HMI.

Nothing in this path has run on a head unit. It is built from reconstructed
interfaces and must be validated on a bench before use in a vehicle.

## Provenance

The service names, request and information ids, payload layouts, controller
message formats and DSI library ABI below are protocol facts. They were
published by the NBT-AAD project (Supra-iDrive6-Android-Auto), which
reverse-engineered them from the head unit and observed controller messages on
cars. NBT-AAD's code is under the PolyForm Noncommercial license. No code was
copied; `src/most/codec.cpp`, `src/most/ccs.cpp` and `src/most/input.cpp` are
independent C++11 implementations. The interface version, request and
information ids, the message layout and the client's virtual table slots have
since been checked against the vendor libraries of firmware NBTevo_Y21432J; see
[head-unit-interfaces.md](head-unit-interfaces.md). The controller message
formats remain NBT-AAD's observations.

```mermaid
flowchart LR
  CTRL["iDrive controller<br/>and favourite keys"] -->|"MOST: FBlock 0xE5, 0x15.0C"| SRV["DSYSMOSTServer"]
  SRV --> HMI["iDrive (HmiMain3D)"]
  SHIM["Capture shim in iDrive"] -.->|"keeps the keys from iDrive while<br/>the manager or an application is shown"| HMI
  SRV -->|"DSI client NBTMGR_INPUT"| GUI["Manager GUI<br/>menu navigation"]
  SRV -->|"the host's MOST client"| HOST["Application host<br/>decodes once"]
  HOST -->|"NBT_CONTROLLER_FD=8<br/>16-byte states"| APP["Application<br/>nbt::controller::Input"]
```

## Components

| File | Role | Host tests |
| --- | --- | --- |
| `src/most/codec.cpp` | Bounded parsers for DSYSMOSTServer `MessageType` and Registry payloads; registration payload builders. | `tests/test_most_input.py` |
| `src/most/ccs.cpp` | Controller decoder: MOST status messages to `nbt_input` (up, down, select, back, home). | `tests/test_most_input.py` |
| `src/most/input.cpp` and `src/most/dsi_client.cpp` | Load the DSI library with `dlopen`, register the client, decode messages on the library's connection thread and write one byte per input to a non-blocking pipe. | Against `tests/fake_dsi.c`, a host library that exports the same symbol names. |
| `src/most/dsi_functions.cpp` | The same client through BMW's C DSI functions (NBT, below). | Against `tests/fake_dsi.c` too. |
| `apps/manager/main.cpp` | Reads the pipe and applies input to the GUI controller. | `tests/test_manager_gui.py` |

## Sequence

1. `dlopen` `/opt/sys/lib/libsys_dsi_colibry.gpp.so.8` (or the `/fs/sda0`
   copy) and resolve `CDSIConnection`, `CDSIClient` and `CDSIOStream` members.
2. Construct a connection and a client for `MOSTSubSystem.DSYSMOSTServer` 4.5.
   Copy the client virtual table and replace slots 3 (attached), 4 (detached)
   and 7 (data). Add the client and run `CDSIConnection::start` on a detached
   thread. All callbacks and requests happen on that thread.
3. On attach, send request `0xF` (register client, name `NBTMGR_INPUT`) and
   subscribe to the attributes and information ids the HMI's MOST client uses.
4. On information `0x80000000` with an accepted client id, subscribe to
   `0xC0000000` and send request `0x1` (register device controllers) for FBlock
   `0xE5` instances `01 02 03 05 10 12 14`.
5. Information `0x80000001` carries MOST messages. The decoder uses status
   messages (op `0xC`) from FBlock `0xE5`.
6. Attribute `0xC0000001` (Registry, subscribed in step 3) lists the FBlocks
   present in the car. It does not affect input; with the debug log on it is
   logged as `MOST registry` lines (layout in `head-unit-interfaces.md`).

<a id="original-nbt-x86"></a>

## NBT (x86)

Same client, same messages, through BMW's C functions instead of its C++
classes (`src/most/dsi_functions.cpp`, unit profile `kDsiFunctions`):

- Library `/opt/sys/lib/libsys_dsi_base.so.2`: `DSIInit`, `DSIClientInit`,
  `DSIClientRun` (one client's loop, on our detached thread),
  `DSIClientSendRequest`, `DSIClientSetNotification`, `DSIOpen`, `DSIWrite`,
  `DSIClose`, `DSICreateId`. Callbacks are three pointers in the client
  object (attached, detached, data; `dsi_c_abi` in
  `include/nbt/platform/dsi_abi.hpp`).
- The C++ classes (`libsys_dsi_colibry.so.3`) need Dinkum's C++ runtime
  (`libcpp-ne.so.4`), not ours. The C library still pulls it in: opened with
  `RTLD_GROUP`, it binds within BMW's libraries. Without it, libcpp-ne took
  our libstdc++'s same-named functions and the process crashed at exit (x86
  VM).
- Server `MOSTSubSystemIntel.DSYSMOSTServer` 4.4, as HmiMain3D asks for it
  (`MOSTSubSystem` is an alias there). Requests, information ids, attributes
  and the `MessageType` layout are NBT EVO's.
- Controller: the older `CentralControlSystem` on FBlock 0xE5 (0xC10, 0xC20),
  which `src/most/ccs.cpp` already decodes; HmiMain3D has no 35up handler.
- No capture shim: HmiMain3D links the DSI code statically. iDrive receives
  every key as well. The focus hold keeps the knob, pushes and press inert
  (blank state 14) and holds 14 again after BACK pops it to 15; the manager
  handles that BACK itself. OPTION, MENU and the hard keys reach iDrive, which
  takes the screen: the manager steps aside. iDrive takes MENU on that state
  only at times (emulator): the manager leaves on MENU itself, with or
  without a window.
- Closing: event 51 returns iDrive to native state 617, the Multimedia list
  holding the entry (`plugin/make_resources.py --original-nbt`; NBT EVO's XML
  keeps 20). Each unit's HMI generation rules
  (`hmigen_generationrules.pbg`) give, per `applicationType`, the state
  whose list takes its entries: NBT EVO's `Multimedia` record says 20, the value
  that works in cars; the NBT's says 617. Its
  `Settings__SpecialVehicle` record says 4542, the `NativeStateID` BMW's own
  x86 plugin (SecurityMenu, that type) fires to leave. HmiMain3D (x86) has
  617 as the target of transitions from several Multimedia states.
- Checked: host fake (`test_original_nbt_through_the_c_functions`); x86 VM
  with the unit's library: every offset in `dsi_c_abi`, client start, clean
  exit; an emulator running the unit's HmiMain3D and MOST services: attach,
  registration, rotation, push, BACK and MENU, the hold, event 51 landing on
  the Multimedia list (`original-nbt.md`). Needs a unit: the same in a car.

<a id="vmostd"></a>

## EntryNav2 (vmostd)

No DSI there: BMW's daemon `vmostd` has the MOST bus, and programs talk to it through
`/usr/local/lib/libvmostclient.so.1` (`src/most/vmost.cpp`, `src/most/vmost_bus.cpp`, unit
profile `kVmost`). They answer DSYSMOSTServer's requests in its payloads, so what is above them
is the same on every unit.

- Calls used: `vmostConnect` (with a thread of its own), `vmostFblockShadowRegister` (hand us
  this FBlock's messages), `vmostMostMsgSend`, `vmostOwnAddrGet`, and the variable `connected`.
- Every program has the unit's one address, iDrive's too. A request to end reports
  (`Notification`, control 2 or 3) would end iDrive's: it is not sent.
- The registry comes from the network master on request (`02.00.A01`, Get): asked at 0x0400,
  then at 0x03C8, each second until it answers.
- vmostd passes on a function's messages to the programs that asked for them alone. For each
  registered controller in the registry the manager sends `Notification` Set with FFFF as the
  address, as iDrive does: 0xC46, 0xC47 and 0xC4F, or 0xC10 and 0xC20 for instances 1 and 2.
  Sent again with every registry.
- The controller is E5.03 with the NBT EVO's messages. iDrive receives them as well; its focus
  hold is the NBT EVO's.

## Controller mapping

| Controller | Input |
| --- | --- |
| Rotate clockwise, per detent | Down |
| Rotate counter-clockwise, per detent | Up |
| Push (on press) | Select |
| Tilt up / down | Up / Down |
| Tilt left, BACK key | Back |
| MENU key | Leave the manager (refused while installing) |
| OPTION key (the first hard key slot that is neither MENU nor BACK: slot 2 by default) | An application's settings, on the main menu |
| Push held 1.5 s on a running application | Stop it (held on one that does not run: nothing) |
| Tilt right, other keys | Ignored |

CCS35up controllers (default instance `0x03`) send rotary/push/tilt state in
function `0xC46` and hard keys in `0xC47`/`0xC4F`. In `0xC46`, byte 4 is the
tilt as a 12-step clock starting at 1: 0 centred, 1 up, 4 right, 7 down, 10
left, diagonals 2, 5, 8, 11, held until it returns to 0 (as recorded from a
car's controller; the HMI's `rcs::rotaryDeflectionToMost` in
`libhmiremoting.so` produces only these values). The manager's ranges (12-2 up,
3-5 right, 6-8 down, 9-11 left) take them as such. Older CCS controllers
(default instance `0x01`) send rotation in `0xC10` and buttons in `0xC20`.
A rotary jump of more than 16 detents is treated as a counter re-base. Losing
the link forgets positions and held keys.

## Configuration

Instances and key slots vary by car. The defaults above can be overridden with
`/var/opt/nbt-manager/manager/controller.conf`; `config/controller.conf.example`
lists every key with its default and the format is described in
`include/nbt/controller_config.h`. The file must be a regular file owned by the
manager root's owner and not writable by group or others. It is read when the
GUI starts:

| Key | Meaning | Default |
| --- | --- | --- |
| `knob_instance` | CCS35up controller instance | `03` |
| `ccs_instance` | Older CCS controller instance | `01` |
| `instances` | FBlock `0xE5` instances registered for (1-8, must include both) | `01,02,03,05,10,12,14` |
| `invert` | `1` reverses the rotation | `0` |
| `knob_menu_slot`, `knob_back_slot` | CCS35up hard key byte index (0-6) | `0`, `1` |
| `ccs_menu_slot`, `ccs_back_slot` | Older CCS key sensor bit (0-6) | `0`, `1` |
| `release` | `1` unregisters the controllers when the GUI exits (request `0x5`) | `0` |

An invalid file (unknown or repeated key, bad value, MENU equal to BACK, a
controller instance not registered) is ignored as a whole: the defaults apply
and the application list shows "Controller config invalid; defaults used".

The GUI stays open while input is available and closes after two minutes
without input. Without the DSI library it remains a preview that closes by
itself. Neither the idle timeout nor MENU closes the GUI while an installation
is in progress.

## iDrive focus hold

The HMI receives the same controller input as the manager. While the manager
window is shown, the plugin therefore holds iDrive on an inert state of its own,
so a knob turn or push selects nothing in the iDrive menu underneath. This
follows the approach NBT-AAD validated on cars for Android Auto, itself modelled
on how iDrive holds its native CarPlay state; no NBT-AAD code was copied.

- `plugin/NbtManager.xml` adds a blank state 14 with a parent state 15. Neither
  has a selectable component. Focus event 52 opens 15, event 50 enters 14 and
  event 51 returns to the list holding the entry (native state 20, its
  `insertStateID`; 617 on the NBT, below).
- iDrive takes event 50 only while 15 is on top: fired from another list it
  is ignored, and a knob push meant for the manager then also selects the
  manager's entry underneath. NBT-AAD likewise fires its blank-state event only
  from its own menu. So the entry fires event 52, and once 15 has focus the
  plugin fires event 50 at once.
- The plugin registers focus handlers (type 1, one bool) for both states and
  polls every 250 ms on its own thread with a posted `bmw::Runnable`. The
  decisions are in `src/gui/hmi_hold.cpp` (host tested in
  `tests/test_hmi_hold.cpp`).
- Focus events go out from a sender thread of the plugin's own:
  `triggerEvent` waits for iDrive's main thread with no timeout, so an event
  that never returns must not block iDrive's thread. An event not answered
  within 3 s drops the hold, sends the GUI aside, and logs a snapshot of
  iDrive's threads (again at 10 s).
- Selecting the entry starts the launcher and fires event 52. The GUI counts as
  running while `manager/gui.lock` is write-locked and its liveness file is
  fresh.
- **The GUI covers iDrive only while iDrive is held.** It starts hidden, its
  window posted (so LayerManager makes the surface) but off the panel and its
  controller input ignored. The plugin writes `show` once iDrive is on 14 with
  the GUI running. If the hold never takes, the manager never covers iDrive's
  menus, a camera view or a warning, and the debug log says so (no `iDrive
  signal show` after `shown once iDrive holds its focus`).
- The GUI takes controller input only while its surface is on the panel, not
  merely once told `show`: before LayerManager has put it there, or after
  Android Auto has taken the layer (checked once a second), nobody sees it.
- **An application keeps the hold.** When `START` answers `OK screen`
  (`PROTOCOL.md`), the GUI puts the application's surface 1291 on the panel in
  place of its own once LayerManager has made it (a direct swap: iDrive does
  not show in between). The GUI stays running, hidden and
  ignoring input, so the plugin keeps iDrive on 14 and the knob drives only the
  application, which reads the controller itself. When the application ends
  (BACK in it: `RUNNING` stops listing it, even if its surface stays on the
  layer undrawn, as on the car), its window goes, or it never appears within
  10 s ("<app> did not appear", which also sends `STOP <app> fault` to release
  `surface.lock`), the manager comes back on the panel with its
  list. Across both the manager and a foreground application, continuously
  holding the hard `BACK` button (excluding rotary left tilt) for 5 seconds
  triggers the forced escape (`5 s BACK escape triggered; stopping` in the GUI;
  during a package installation the GUI ignores it and keeps installing, but the
  capture record keeps the 1.5 s watchdog and the shim's escape, so iDrive still
  gets its controller back): the shim (when active) latches capture off
  for that session generation, and the GUI flushes `STOP <app> fault` if an
  application is running, writes `off` to capture control, and exits cleanly.
  When any surface but ours takes the layer (Android Auto), the GUI
  exits and the plugin returns iDrive to its list.
- **An application that holds iDrive itself** (`hold`, `panel`: Android
  Auto) and that the driver chose in the list: the GUI exits once its hold
  begins (`<app> holds iDrive; the manager closes for it`), and the plugin
  holds iDrive for it ([app-bridge.md](app-bridge.md), "Chosen in the
  manager"). While it holds, iDrive does not get BACK or OPTION; when it lets
  go with BACK down (Android Auto's BACK hold), the manager opens in its place
  ([input-capture.md](input-capture.md), "BACK and OPTION while an application
  holds iDrive").
- BACK pops iDrive from 14 to 15; the manager uses BACK itself, so the plugin
  returns iDrive to 14, from the parent state's focus callback, at once:
  iDrive takes a BACK 0.1 to 0.5 s after the press, and waiting for the next
  poll would let a second BACK or a knob turn take iDrive to its list.
- When iDrive takes the screen, the GUI writes the last 48 controller
  messages its MOST client received, raw and oldest first, to the debug log
  (`controller messages before iDrive took the screen`, then lines like
  `-120 ms 05.03 fkt C46 op C len 6: ... -> 1`, the last number being the
  inputs decoded; `src/most/input_trace.cpp`).
- Keeping iDrive from receiving the controller requires the early-boot
  `DSIClientDataResponse` preload shim (`/var/opt/nbt-manager/state/manager/libnbt-capture.so`,
  loaded through iDrive's environment file, which `NBTRLS2` setup names in
  `starter.cfg` and the manager arms and keeps by itself; see
  [input-capture.md](input-capture.md)). The car build is **active**
  (`-DNBT_CAPTURE_OBSERVER=0`): while the
  manager or an application is on the panel, iDrive gets none of the knob
  (0xC46), the controller keys (0xC47/0xC4F), the older controller
  (0xC10/0xC20) or the favourite keys (FBlock 0x15, 0xC02), presses and
  releases alike (a favourite's release would run it). Volume stays with
  iDrive: AudioMaster 0x20, the centre stack's volume button 0xC01 and the
  rear volume functions are never inspected. Capture is off whenever iDrive
  takes the screen (`aside`: warnings, cameras), within 1.5 s of a hung or
  dead GUI, and after the 5 s BACK escape. Side effects: iDrive's first knob turn after the manager closes moves by the detents
  turned inside it (its rotary counter missed them), and a key pressed before
  the manager showed and released inside it stays pressed in iDrive until
  pressed again (a favourite key held that way could store a favourite).
  The manager and its applications are unaffected: they read the controller
  through their own MOST clients, not through iDrive.
  Stopping HmiMain3D is not an option: a stuck HMI makes other processes miss
  their heartbeats within about 20 s and the watchdog resets iDrive.
- MENU, NAV, MEDIA and the other hard keys, Check Control warnings and camera
  views can take the screen from state 14. The plugin writes `aside` to
  `/dev/shmem/nbt-manager-hmi` and gives iDrive the panel. During an installation
  the GUI stays hidden and the worker keeps running.
- App Manager can wait briefly for a temporary focus change. The plugin writes
  `pause` so the GUI hides and releases its input, and writes `show` if iDrive
  restores focus to state 14. A Bluetooth track or playback update allows one
  focus request if iDrive has confirmed the same graphical context as before,
  no native key was used, and the car is out of reverse and park assist.
  Otherwise a sustained focus loss ends with `aside`.
- An application the GUI showed is paused there, so it does not keep reading
  the controller or playing sound behind iDrive: the GUI sends its host `SIGUSR2`, and the host stops the application's process
  group (`SIGSTOP`), drops MOST messages and gamepad input for it instead of
  queueing them, and holds its heartbeat check. Selecting the application in
  App Manager again continues it (the show request) with a fresh heartbeat
  window; after 2 minutes paused the host stops it (`SIGTERM`, then
  `SIGCONT` so it handles it). `src/process/app_pause.cpp`,
  `src/gui/app_aside.cpp`, `tests/test_app_pause.cpp`.
- When the GUI exits while iDrive is on 14 or 15, the plugin fires event 51.
- iDrive refuses focus events while a popup is open, and, after the car
  starts, ignores event 52 from the menu it restored until the driver goes
  there anew (car, 0.5.3, 2026-11-28: 53 s, until MENU and the entry again).
  The plugin retries up to four times, a second apart, from the second try
  with event 51 first (back to the entry's list, as the driver's MENU), then
  leaves iDrive alone for that hold (`hold phase ...: reopen (list, then
  open)` in the log).

The signal file holds one line, `<sequence> aside|show`. The GUI takes the
sequence already there as stale before it first writes its liveness file, so a
`show` the plugin sends as soon as it sees the GUI alive is never missed, and
ignores lines that do not parse. Both files are rewritten in place (one
`write()`, then `ftruncate()`): truncating first let a reader find them empty,
which NBT-AAD hit with its own state file. Both `/dev/shmem/nbt-manager-hmi` and
`nbt-manager-hmi.alive` are opened with `O_NOFOLLOW`, `FD_CLOEXEC`, `0600` on
creation, owner (`st_uid == geteuid()`) and `lstat`/`fstat` inode verification
so foreign or symlinked shared-memory entries are rejected (`src/gui/hmi_hold.cpp`).

iDrive's own short displays (`nbt/gui/brief_aside.hpp`): when a listed display
(today only context 1695, Driving Experience Control, measured on NBTevo_U19384I) takes the screen from an
application on the manager's panel, with no key just before and nothing the car
needs, the plugin first writes `<sequence> keep` to
`/dev/shmem/nbt-manager-hmi-keep` and then the usual `aside`. The GUI pauses the
application and gives iDrive the panel as for an installation, but stays open
with its worker. When iDrive gives the blank state back by itself, the plugin
writes `<sequence> resume` and then `show`, and the GUI asks the worker to show
the paused application again, with no new start. An application that ended
while kept is not started again, and a start the worker refuses (`ERR ...`) is
not left on an empty screen: in both cases the GUI shows the manager's list,
saying why. If iDrive restores the
manager's parent state instead, the plugin asks once for the blank state, and
its focus resumes the same way. The car comes first: while it needs the screen
(reverse, a call), the plugin neither resumes nor holds, also in the poll that
follows the blank or the parent state's focus event, and ends the keep with
the plain `aside`. A key, a context not
listed for 1 s, or 15 s with no hand-back end the keep the same way
(the GUI closes as before); the GUI also closes by itself after 20 s. The keep
file is opened with the same checks as the signal file. A GUI that does not
read it, or finds it missing, garbled or naming another sequence, closes on the
`aside` as before. After such an `aside` the return tracker brings the
application back as for any other interruption (by the parent state's focus
too), with the note the GUI wrote as it paused it.

## Camera views

Camera views can open from the camera button with neither reverse nor a PDC
change, and as a `GFXIDENTIFIER_INVALID` screen. Re-holding can cover the
camera, which is why the plugin never re-holds after iDrive takes the screen.
Contexts 1023 (F-series NBTevo_Y24073J) and 692 (Supra Top View) are camera
contexts too; see [bridge-design.md](bridge-design.md). The bench checks include the
camera button and returning from it.

## Touch screen

On a head unit with a touch screen, the manager's own screen takes touches
too (`include/nbt/gui/touch_input.hpp`, `src/gui/gui_touch.cpp`):

- **Source.** The touch controller's UDP datagrams to port 30567
  (`head-unit-interfaces.md`, "The touch screen"). The socket bound last takes
  them all. The GUI binds it while its own screen or an application is on the
  panel. Closing the socket gives iDrive its touches back.
  The debug log says `touch: taken while the manager is shown`, `touch: taken
  for the shown application`, `touch: kept from iDrive` and `touch: back with
  iDrive`.
- **Gestures**, one finger (the first down): a tap on a row is a turn to it
  and a push (as the controller would, key by key); a tap anywhere answers a
  dialog's one button; a drag up or down moves the focus a row per row
  travelled; a swipe to the right over a quarter of the panel is BACK.
- **Coordinates** are panel pixels, scaled to the frame the GUI draws.
- **Applications** can opt into [touch input](app-bridge.md#touch-input) with
  bridge 1.10. Input goes to the app while its surface is shown, again after
  iDrive took its focus for a moment and gave it back (`pause`, then `show`,
  the app on the panel throughout: its channel is found again). Without it,
  touches do nothing from the application's start until iDrive has the screen:
  iDrive works on under the application, and a finger there would open its
  menus and leave the application (0.55.0 and older).
- **Hand gestures** (BMW Gesture Control) share the port and stay iDrive's:
  volume and next track work over the manager and applications once the screen
  has been touched, over an application without touch at once
  (`touch: hand gestures go on to iDrive`).
- No setting; a unit without a touch screen sends nothing.

## Limits

- The state and event numbering, the focus handler type, `triggerEvent`, `post`
  and the `Runnable` layout follow NBT-AAD and the framework's exported symbols.
- The capture shim holds the hard keys back while the manager or an application
  is shown; NAV, MEDIA, COM and MAP then do nothing in the manager, and MENU
  closes it with iDrive returned to the entry's list (event 51).
- Unregistration is off by default. With `release=1` the GUI asks the
  library thread to send request `0x5` (`unregisterDevCtrls`) at its next
  callback when it exits (also on SIGTERM), then stops delivering input, and
  waits at most 300 ms. The payload mirrors request `0x1` (client id, count,
  keys): the library declares the same arguments for both
  (`head-unit-interfaces.md`); whether the server accepts it is a bench check.
  Requests are only ever sent
  from the library's thread, so a release needs some MOST traffic after the
  exit request; without it the log shows `controller release timed out` and
  registration is left to end with the process.
- Object sizes, member offsets and the stream constructor signature are
  firmware-specific assumptions. The virtual table slots (3, 4, 7) match the
  `CDSIClient` of NBTevo_Y21432J, whose table has 8 entries, the number
  `src/most/dsi_client.cpp` copies. FBlock 0xE5 and its functions are confirmed as
  `CentralControlSystem` (0xC10 `ccsRotaryEncoder`, 0xC20 `ccsPushButton`)
  and `CentralControlSystem35up` (0xC46 `RotaryEncoderState`, 0xC47
  `PushButtonsState`, 0xC4F `PushButtonsState2`).

## Bench validation

Run these as part of [bench-checklist.md](bench-checklist.md), with the debug log
on: it records MOST registration, every decoded input and the focus hold.

1. The GUI loads the library and the log shows a registration reply with a
   valid client id. Missing symbols leave the GUI in preview mode.
2. Rotate, push, tilt, BACK and MENU produce the mapped inputs, in both
   directions and on both controller protocols where available.
3. While the manager is shown, knob turns and pushes do nothing in iDrive.
   BACK keeps iDrive on the blank state; NAV, MEDIA, a Check Control warning
   and the reverse camera close the manager (or hide it during an
   installation), and the entry brings a hidden manager back. After the manager
   exits, iDrive is on the entry's list.
4. The HMI's own controller handling is unchanged after the manager exits, and
   no MOST communication setting changes.
5. Repeated open and close, and loss and return of the MOST link, neither leak
   registrations nor stop input. Repeat with `release=1`: the log shows
   `MOST controls released` and `controller release done` at each exit, the
   HMI's own controller handling is unaffected, and the next open registers
   and receives input again.
6. The complete flow works: list, session, pairing by QR code, review, two
   confirmations, installation, health check and result. MENU during
   installation does not close the GUI.


## Phone opening

The one-second plugin poll reads the signed door's fixed wake marker and, only
after the stationary/home/display gate passes, follows the same `HmiHold::entry`
and event 52/50 path as a menu selection. No HTTP input can synthesize a knob
press or approve an action. Pairing, install/recovery and phone-requested
uninstall default to refusal and require actual controller input in the GUI.

The plugin subscribes to driving.speedActual and hmi.graphicalContext and also
requests them each second; only callbacks update their receipt timestamps.
Speed changes enter the optional debug log for ordinary-drive observation.
The display probe accepts surface 256 with only hidden surfaces beside it;
a shown one (Android Auto from elsewhere on screen) or no answer within 3 s is
busy, and the log says which; an application of ours holding iDrive is no
obstacle. Automatic opening refuses camera views (contexts 692 and 1023, a
`Camera` widget), reverse gear and park assist (`driving.gear` 2,
`sensors.PDCStatus` 1) and is on unless switched off (Settings › Phone › Open
from phone).

A phone's opening asks iDrive for nothing (`nbt/gui/phone_show.hpp`,
`tests/test_hmi_hold.cpp`): as soon as the GUI runs, its window goes on the
panel in place of iDrive's screen, the capture shim keeps the keys from iDrive
and the GUI takes touch, as for any opening. iDrive stays on the screen it
showed, so closing the manager (BACK or MENU on its list) shows that screen
again. Up to 0.18.7 the plugin asked iDrive to move to the manager's states (a
popup, then event 54 from it): iDrive refuses that while its welcome screen
(context 1171) or one of its popups is on top ("Focus and popup events" in
[head-unit-interfaces.md](head-unit-interfaces.md)).

- Without the hold, the plugin watches for iDrive needing its screen: a camera
  view, reverse gear or park assist sends the manager aside at once, iDrive's
  visible screen changing for a second (a call, NAV, a warning, its popups)
  too. From the welcome screen, iDrive's first screen after the car switches
  on is no such change: it becomes the one watched.
- A number key that the shown application leaves to iDrive (`number-keys`) and
  whose favourite is the screen iDrive is on already changes nothing to watch:
  a second after such a press (state 2, not a finger resting on the key) with
  the screen unchanged, the manager steps aside all the same, so the driver
  sees what the key chose (issue 17: shortcut 6, CarPlay, over iDrive's CarPlay
  screen did nothing). With a hold nothing changes: iDrive leaving the blank
  state tells the plugin. A shim that does not report presses (an older one
  still loaded): as before, until iDrive starts again.
- iDrive's welcome screen stays until iDrive gets a key, and Bluetooth waits
  for it: over that screen the capture shim hands iDrive one MENU press, so it
  goes on to its menu under the manager ("A key for iDrive" in
  [input-capture.md](input-capture.md)).
- An application of ours on the panel (its hold): the manager opens over it,
  which tells it `aside`; once the manager has closed, it comes back ("Coming
  back after an interruption" below).
- A manager already open with an application in front (started from its
  list): the plugin signals `front`; the GUI pauses the application, shows its
  list, and hands the panel back to it when the driver closes the manager.
- The phone hears `open` only once the manager is shown; after 20 s it hears
  `busy` and a manager that never got the screen is sent aside (it exits).
- The door repeats a wake's outcome to the phone, a refusal for 3 s after it
  was first told: a request after that is a new try.

Log: `phone wake: opening the manager (screen <n>[, over <app>])`, `phone wake:
the manager shown over iDrive's screen <n>, iDrive left there`, `phone wake open`,
then on the way out `phone wake: iDrive needs its screen; the manager aside`,
`<app> comes back: the manager closed`, `iDrive signal front
(the phone)`. See [phone-access.md](phone-access.md) and the signed commands in
[PROTOCOL.md](../PROTOCOL.md).

## Coming back after an interruption

Every application of ours that left the screen for something that passes
comes back by itself, the same way for all of them (`nbt/gui/app_return.hpp`,
`plugin/app_return_poll.cpp`):

- Reverse, park assist, a camera or a call can be reported up to 2.5 seconds
  before the app steps aside or up to 5 seconds afterwards. Manager waits
  for one second clear before bringing the app back.
- After an interruption without a car signal, iDrive can restore the app by
  returning to the plugin's blank state or refocusing its inert parent.
  Manager waits while the car still needs the screen.
- A key by which the driver chose another function of iDrive's, pressed within
  1.5 seconds before the app steps aside or while it waits, suppresses automatic
  recovery; iDrive can still return directly to the blank state. The capture shim
  classes each key that reaches iDrive (`nbt_capture_native_key`, the record's
  detail): only MENU and the mode keys (COM, MEDIA, NAV, MAP: a hard key slot that
  is neither BACK nor OPTION) are such a choice. A number key pressed and the
  centre stack's AM/FM and MODE keys are one unless the car needed the screen
  at that poll or the one before (a station chosen during a call is none). The
  knob's push, turn and tilt, BACK, OPTION, any release and a finger resting on
  a number key never are: a call accepted or ended with the knob, or a camera
  view moved with it, brings the app back (0.55.0 to 0.57.1: any key that reached
  iDrive kept it away, an app's own push a second before the call included). A
  key from a shim that does not class it (an older one still loaded) is no
  choice either, as up to 0.54.
- The phone opened the manager over it: it comes back once the manager closed.
- Shown by the manager (`show`): the GUI paused it and named it in
  `/dev/shmem/nbt-manager.app-return`, unless it had just ended; the manager
  opens and starts it again as an App shortcut does, which continues it.
  Within 110 s: its host stops a paused application after 2 minutes.
- Holding iDrive itself (`hold`, Android Auto): held again on its request and
  its host asked to show it (`--return-app`). Within 30 minutes.
- The driver opening the manager, or an application taking iDrive, ends the
  wait.

Log (plugin): `<app> left the screen (iDrive took it)`, `<app> comes back: the
car no longer needs the screen`, `call on line <n>: started`, `phone wake: a
number key ran in iDrive on the same screen; the manager aside`.
