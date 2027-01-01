<!-- SPDX-License-Identifier: MPL-2.0 -->
# NBT (x86)

NBT Manager on the NBT (HU_NBT, builds `NBT_…`,
`head-unit-builds.md`). Its QNX programs, PluginApp library, capture shim
and `nbt-runner` build for it. The car-screen menu uses WAL.

## Rule: one platform

- One SDK builds applications for both units. Each CPU needs its own
  package. On the NBT, applications draw frames on the CPU and
  submit them with `present_pixels()`.
- Unit differences stay in a few seams chosen at build time (CPU, `__X86__`),
  never in copies of a file or of a build rule.

## The unit

| | NBT | NBT EVO |
| --- | --- | --- |
| CPU | Intel Atom E6xx, i386 | ARMv7 |
| QNX | 6.5 | 6.5.0 SP1 |
| Graphics | NVIDIA, OpenKODE/EGL, WAL layers | QNX Screen, LayerManager |
| C++ library of BMW's plugins | `libcpp-ne.so.4` (Dinkum) | `libstdc++.so.6` |
| Plugin folders | `/opt/hmi/data/ro/Plugins`, `/var/opt/hmi/data/rw/Plugins` | `/opt/hmi/ID5/data/ro/Plugins` |
| Our plugin | `/var/opt/hmi/data/rw/Plugins/NbtManager`, no remount | `/opt/hmi/ID5/data/ro/Plugins/NbtManager`, `/fs/sda0` remounted |
| `platform=` (releases, packages) | `qnx6.5-x86` | `qnx6.5-armv7le` |
| Builds (`nbt_version.txt`) | `NBT_…` | `NBTevo_…` |

## Unit profile

`include/nbt/platform/unit.hpp`: what differs, one entry per unit
(platform id, ELF machine, build prefix, plugin folder, partition to remount,
the starter file the capture shim edits, QNX Screen, DSI libraries), chosen by CPU (`__X86__`). Host
builds are NBT EVO; host tests (`NBT_TEST_PLATFORM=ID`) and
`nbt-verify`/`nbt-verify-release --platform ID` select the other.

- A manager takes only releases and packages of its own platform, whose
  programs are its CPU's ELF (EM_ARM, EM_386).
- Install: QNX 6.5 and the build's CPU (ARMv7 flag on ARM; any x86).
- Self test `unit.firmware` passes for the build's own unit; `manager.shim`
  is skipped, "not on this unit"; no test applications in an x86 release.
- No capture shim on the NBT (no `starter.cfg` in its profile): an
  x86 release carries none ([Capture shim](#capture-shim)). The unit's own
  starter files (`starter.cfg.0x10ee`, `.0x1c42`) are left untouched.
- The GUI uses a KD window on WAL and can fall back to headless operation.
- MOST through BMW's C DSI functions (`libsys_dsi_base.so.2`), to
  `MOSTSubSystemIntel.DSYSMOSTServer` 4.4: controller, car data and the rest
  as on NBT EVO (`controller-input.md`, NBT).
- Phone Wi-Fi: iDrive's own access point `uap0`, read, never switched; no
  Wi-Fi Direct group, no second listener (Phone link, below).
- `GET /v1/manager` adds a fifth field, `qnx6.5-x86` (`PROTOCOL.md`); NBT EVO's
  line keeps four.
- `tools/package.py`, `tools/package_release.py --platform qnx6.5-x86`;
  `make release QNX_CPU=x86` passes it (`tools/build_release.py`).

## PluginApp ABI

`plugin/framework.hpp` and `plugin/plugin.cpp` pick it by CPU (`__X86__`).

| | NBT | NBT EVO |
| --- | --- | --- |
| Constructor | `(IDispatcher&, BasicString<char>, Bundle const&, Bundle const&)` | adds `unsigned, unsigned, RHMIInterfaceVersion` |
| Vtable | 28 entries, `onInit` 20, `onFinalize` 21 | 34, 22, 23 |
| `pluginAppInfo` | 20 bytes, no interface version | 24 bytes |
| `Parcel::~Parcel` | inline: `bmw_free` of the word at offset 0 | exported |
| `Runnable` vtable | same | same |
| Menu entry | named `applicationType` (`Multimedia`), at the menu's end | `Custom`, placed by `insertAfterFocusID` |
| Manifest `<file>` | opened as written: `{pluginDir}/libNbtManager.so` | `lib` and `.so` added: `{pluginDir}/NbtManager` |

`make_resources.py --original-nbt` writes the x86 `NbtManager.xml` (the NBT EVO
file with each `Custom` placement replaced by `Multimedia`, the list state
617 and the hold states declared first) and `NbtManager.manifest` (the full
library name).

## Loader

- Plugin folders: ro first, then rw; every `*.manifest` in a subfolder; a
  second plugin with the same `<name>` is dropped.
- `<type>` must be `App`.
- Plugin apps show only when the unit is coded for them: `A4A_REMOTE_APPS`,
  or `REMOTE_HMI` active, or `TERMINAL_UI`. The plugin itself is not checked.
- Unknown XML attributes are ignored; an unknown `applicationType` lands in
  Settings.

## Checked in an x86 emulator

HmiMain3D of `NBT_M15392A` with BMW's own `most`, `mtp2most` and
`servicebroker`, no acceleration; release 0.50.2, then this tree. The
emulator has no WAL, USB, Wi-Fi, sshd or persistent disk, and cannot restart
iDrive.

- Install: the installer's commands (probe, tighten, upload,
  `--bootstrap-manager`, cleanup) answer `INSTALLED`.
- iDrive loads the plugin from `/var/opt/hmi/data/rw/Plugins/NbtManager`
  about 110 s after boot: constructor, the four handlers, `onInit` answers
  1. App Manager shows under Multimedia with its icon; shortcuts 1 to 3 stay
  hidden with nothing assigned, as on NBT EVO.
- Start: `--door`, the door worker, `PLUGIN loaded`.
- Press: `--open`, release verified, worker and GUI started, no window (no
  WAL server there), `DISPLAY failed` recorded, iDrive responsive.
- Hold: from the list holding the entry, this iDrive opens a pluginApp's first
  declared state and that state's children only. With NBT EVO's order (preview
  state 10 first) events 52 and 50 returned and nothing moved; the x86 XML
  declares 15 and 14 first (`make_resources.py`). Then 52 and 50 take the
  screen, the knob and pushes do nothing in iDrive, BACK pops 14 to 15 and
  the plugin holds 14 again.
- Its iDrive refuses a `focusEvent` after ten uses, until it restarts ("FocusEvent counter > 10",
  `CFocusEvent::perform`), and the manager's window then has no controller. Each id has its own
  count: `make_resources.py` declares 50, 51 and 52 a hundred times each, 100 apart, and the plugin
  uses them in turn (`kFocusTurns`).
- Test events numbered 102 and 112, the ids of an action and of a model
  elsewhere in the file, moved nothing: event ids stay unique among all ids.
- Controller: MOST attached, client registered, FBlock 0xE5 rotation, push,
  BACK and MENU decoded from iDrive's own controller service.
- MENU on the held state: iDrive took it at once on most presses (`hold
  phase 3: aside`, its main menu) and ignored it on others (2 of 6, both
  in a session after one closed with BACK; another such session took it).
  The manager now leaves on MENU itself, as with a window and on NBT EVO
  (`menu with no window: closing`): event 51 then leaves the hold, and iDrive
  ends on its main menu either way (3 of 3).
- After a BACK close, iDrive went back to the empty held state once, 6 s
  after event 51 had taken it to the list; MENU left it.
- Closing: event 51 returns iDrive to the Multimedia list (native state 617),
  the entry highlighted.
- No window: BACK closes the manager (`back with no window: closing`), not
  the two idle minutes on the held state.
- Pairing: `--pair-phone wifi` answers `UNAVAILABLE network-unavailable`
  without `uap0`; `usb` waits, then `TIMEOUT`, without a USB stack.
- The plugin's programs take no `LD_PRELOAD` from iDrive on this unit
  (`hmi_environment.hpp`). The unit's starter (`starter.cfg.0x10ee`,
  `.0x1c42`) gives HmiMain3D none; the emulator's own preloads load only
  inside HmiMain3D and ended the launcher at its start.
- The emulator makes `/var/opt/hmi/data/rw` mode 0777, which the install
  refuses (`plugin folder writable by other users`). A unit's mode is
  unknown.

## Build

```sh
source "$QNX_ENV"
make qnx qnx-plugin qnx-capture qnx-runner qnx-check QNX_CPU=x86 QNX_ENV="$QNX_ENV" \
  QNX_SCREEN_LIBDIR=/path/to/unit/syslib RHMI_LIBDIR=/path/to/unit/lib
```

- `QNX_CPU=x86` (default `armle-v7`, NBT EVO): same sources and rules, output
  in `build/x86/` unless `BUILD_DIR` is given. Passed on to the SDK
  (`libs-qnx-sdp`, `nbt-runner`).
- `QNX_SCREEN_LIBDIR`: the unit's system libraries (`libc.so.3`,
  `libstdc++.so.6`, `libcpp-ne.so.4`, `libscreen.so.1`, `libcrypto`, `libEGL`,
  …); `RHMI_LIBDIR`: its `libAppFramework.A.so` and `libCoreFramework.A.so`.
  Linking only.
- x86 changes: `qcc -Vgcc_ntox86`, `ntox86-*` binutils, no NEON or alignment
  flags, zstd without BMI2 (binutils 2.19), every link
  `-Wl,--hash-style=both` (the loader is only known to read DT_HASH).
- C++: programs `_gpp`, `libstdc++.so.6` (the unit's has no symbol versions:
  imports match by name); the plugin `_cpp-ne`, HmiMain3D's `libcpp-ne.so.4`.
- `qnx-check`: no text relocations, DT_HASH, every import defined by the
  unit's libraries (`tools/check_qnx_artifacts.py`). The bundled test applications
  are skipped on x86.

- `make vm-test QNX_CPU=x86`: the menu's redraw digests match the desktop's
  in the SDK's x86 QNX 6.5 VM (`tools/qnx65-vm`, `QNX_CPU=x86`).
- `make vm-manager-test [QNX_CPU=x86]` (`tests/vm_manager_test.sh`), both
  units: a signed release installed as the installer installs it
  (`--bootstrap-manager`, qnx6 RAM disk), `--door` started, its worker asked
  over the GUI's channel (`HELLO`, `STATUS`, `LIST`, `QUIT`), `--open` run
  headless, stopped. On x86 the GUI runs without a window past the 10 s that
  confirm a release, setup succeeds (no capture shim in the release),
  `--display-probe` answers 2 and `--pair-phone wifi` `UNAVAILABLE` (no
  access point). Key pair from `NBT_KEYS_DIR` (default
  `~/.local/share/nbt-manager/keys`), else a throwaway one. The ARM VM has no
  network stack (`io-pkt-v4`): the channel and `--open` steps are skipped
  there.

## Capture shim

None on this unit, by decision. NBT EVO's shim replaces `DSIClientDataResponse`
in iDrive through the dynamic loader. HmiMain3D here has its DSI client code
built in: it imports no DSI function, so a preload replaces nothing. The only
calls left to catch are libc's `MsgReceive`/`MsgRead`/`MsgReply`, every channel
of iDrive's at once, with DSI's chunked messages. That is unsafe: HmiMain3D has
no restarts, so a fault there stops iDrive.

| NBT EVO's shim does | Here |
| --- | --- |
| Keeps the knob, push and tilt from iDrive | The focus hold does: blank state 14 takes them (`controller-input.md`) |
| Keeps BACK | The plugin takes 14 again after BACK pops it to 15; the manager acts on BACK itself |
| Keeps MENU, OPTION, the other hard keys and the favourite buttons | Not kept: iDrive takes the screen and the manager steps aside |
| Hides the media connection 0x1d0 (`native_audio` `media`) | Not hidden: `media` gives a launch the interrupt input, as when the shim is not loaded on NBT EVO (`carRunsWithoutShim`) |
| Presses MENU for iDrive's welcome screen when a phone opens the manager | No press: the plugin finds no `nbt_capture_press_key` |
| Keeps BACK and OPTION while an application holds | BACK as above; OPTION goes to iDrive |
| Escape, watchdog, diagnostic ring, the status line | Not needed: nothing is held |
| Its ring feeds the list's note `iDrive gets the keys too (shim not loaded)` and Settings › Status `Keys:` | Neither: the GUI does not watch a ring here (`capture: no shim on this unit` in the debug log). 0.51.0 showed that note as a dialog at every open |

No hint replaces the note. MENU leaves the manager for iDrive's main menu on
both units, as a driver expects. What iDrive does with OPTION on the held
state 14 is not known without a unit (the emulator runs did not press it): if
it takes the screen, the fix belongs in the hold or the controls, not a
dialog.

Not part of the shim, unchanged here: the volume bar, the cluster and HUD
text, `panelBar`/`dumpHmi` (LayerManager, see the display limits).

## Display (static study, no unit yet)

- NVIDIA compositor `WalServer` (`/dev/WAL`), fixed window ids: HMI 0x100,
  MAPVIEWER 0x201, BROWSER 0x300-0x331, EARLYVIDEO 0x400, VIDEO 0x41c.
  Lower z is in front.
- A client: `kdInitializeNV` (mandatory), EGL display and context,
  `kdCreateWindow` captioned with its WAL id, `eglCreateWindowSurface`, then
  visible. `/opt/sys/bin/WalControl` sets visibility, z, size (as
  `LayerManagerControl` on NBT EVO).
- The GLES2 driver compiles no GLSL: only NVIDIA shader binaries. Pictures
  drawn by the CPU (the manager, LVGL, most apps) go through EGL lock-surface.

## Car screen

On by default; not yet run on a unit. No QNX Screen there (its
`libscreen.so.1` lies off the loader's path): the x86 GUI links none.

- Window: `ScreenWindow` opens a KD window on the surface's WAL id (1290 ->
  0x1290), the desktop's size, drawn by the CPU through EGL lock-surface: the
  SDK's `nbt/app/video_kd.hpp` (also `VideoEgl` for x86 applications).
  640x240 at density 2 is 1280x480 on a 1280x480 desktop; the whole frame is
  written at each post. The volume window (alpha) stays in memory.
  If the driver offers no lockable window config with a client API, the
  manager tries a GLES 2 window using the firmware's texture shaders from
  `/opt/hmi/data/ro/common/shader`. It waits for the driver to accept a frame
  before showing the window. If it cannot draw, iDrive stays visible.
- Shown: `layer_manager.hpp`'s `show`, `holds`, `surfaceBound`, `restore`
  run WalControl instead (`src/display/wal_*.cpp`), driven by `Placement` as
  on NBT EVO (plugin open, iDrive's focus back, reverse/call come-back).
  - `show`: `WalControl info` and the window table it prints: libwal 1004f
    (NBT_L15184A, NBT_O16255A) writes it with `printf`, from `[wal] version =`
    to `[wal] TOTAL`; the system log has only its start line. Up to 0.60.3 only
    the log was read, and the menu closed with "no window in WalControl's
    dump" (#21, #31). A tool that prints none: the table from `/dev/slog`, read
    directly (the lines after its own start line, by pid; no `sloginfo`). A
    table that is not whole is refused. Refused too while EARLYVIDEO
    0x400, VIDEO 0x41c or 0x41d is visible, or when no z lies between them
    and iDrive's 0x100 (lower is in front): z = iDrive's - 1, which must be
    above every video window's. A hidden video window behind iDrive does
    not count (iDrive at 256; NBT_M15392A: 0x400 at 300, NBT_L15184A after a
    USB video: 0x41c at 1052); the cameras' windows always do. Then
    `zorder <id> <z>`, `<id> visible 1`.
    The table is logged (`WAL windows:`).
  - While shown, the GUI checks WalServer notices in `/dev/slog` every 200 ms.
    A camera or video window shown, WalServer woken or a record not read
    whole hides our window first. Then a fresh table decides: hidden until it
    permits a return. Other changes (iDrive's z, a video hidden, a window
    made or destroyed) only read the table: ours follows iDrive's z without a
    flicker. A change during the read hides, or waits for the next check. A
    lost reader falls back to table queries. A 15 s refresh covers missed
    notices.
    The gamepad relay checks the application's visible window and video order
    in its own process. It drops input when a query fails.
  - These checks are best effort. Notice delivery, timing and layer IDs still
    need verification on a head unit. Test with the car parked.
  - `restore`: `<id> visible 0` for 0x1290, 0x1291, 0x1292, z put back; the
    launcher runs it after every GUI end. 0x100 is never touched.
- Volume bar: no window of its own (ours are opaque KD windows). The bar is
  drawn over the menu's frames as they are presented, never into them
  (`ScreenWindow::setOverlay`, `src/gui/volume_osd_wal.cpp`), while the menu
  is on the screen; logged `volume OSD: <n>% over the menu`, `volume OSD:
  gone from the menu`.
- Open from the phone: the plugin runs the launcher's `--screen-check`
  (`src/display/wal_check.cpp`), which reads the window table as `show` does
  and prints one line: `SCREEN free` (0), `SCREEN busy 0x<id>` (1, the camera
  or a video visible; `0x0`: no z free in front of iDrive) or `SCREEN unknown
  <why>` (2). Busy: the phone hears busy at once, as on NBT EVO, and iDrive is
  never held. Unknown or no answer within 3 s: the manager opens and its own
  `show` decides (the 20 s wait).
- Safety, automatic: every KD/EGL call under a deadline (open 4 s, each frame
  and close 2 s). A failure leaves this start headless; a call that never
  returns ends the GUI (status 1), which the launcher restarts; headless once
  it failed twice in a row.
- `manager/display`, one line: none (used), `off`, `trying <version>`,
  `failed <version> <reason>`. A first failure leaves `trying <version>
  failed once: <reason>`, and the next start tries again; a second in a row is
  `failed`, which holds for that version only. A `trying` left behind is tried
  once more too (`opening again`). A frame shown clears it.
- Launcher verbs for the installer, one line each (`DISPLAY on`, `DISPLAY
  off`, `DISPLAY trying <v>`, `DISPLAY failed <v>: <reason>`; exit 1 and `DISPLAY
  error <errno>` when the folder cannot be written):
  `--display-status`; `--display-enable` (removes the file); `--display-disable`
  (`off`, wins over everything, from the GUI's next start); `--display-retry`
  (removes a failure; `off` stays).
- Self test: `manager.screen` (`self-test.md`).
- Headless (off or failed): the GUI, worker, phone routes and installs run;
  logged once `no window: this unit's screen (qnx6.5-x86) is not used; running
  without one`, and the reason before it (`car screen not used: ...` or `car
  screen: no window: ...`).
- Tests: `tests/test_car_screen.py` (the SDK's fake stack, a fake WalControl
  writing a fake system log's records).
- For a unit: a lockable window config, `WalControl info`'s lines and z
  values, a free z between the videos and iDrive, `/dev/slog` readable by the
  manager and WalServer's notices in it.

### Limits of the display integration

- **Open from phone**: reverse gear, park assist, a visible camera or video
  window are refused at once (`--screen-check`). Only when the window table
  cannot be read does the phone wait for the manager's own `show` (20 s).
- **Volume bar**: over the manager's menu only. Over an application's
  window there is none, and iDrive's own volume popup lies in iDrive's
  window (0x100), behind ours: raising it would uncover iDrive's whole
  screen.
- **Android Auto** receives a picture-only panel `1282,0,0` on WAL.
  The SDK presents through a private KD window. Camera and video priority
  still need bench verification. Overlays, favourite capture and panel
  touch sizing require further work. See [the panel contract](app-bridge.md#panel).

## Display probe

The x86 launcher's `--display-probe`: what the unit's NVIDIA stack offers,
and on request a window of ours. Libraries opened at run time
(`/lib/libKD.so`, `/lib/libEGL.so`, `/lib/libGLESv2_CM.so`), never linked;
`kdInitializeNV` first; every object made is destroyed on every way out.
Sources `src/display/kd_probe*.cpp` on the SDK's `nbt/app/video_kd.hpp`
(libraries, configs, lock, deadline); tests `tests/test_display_probe.py`
(the SDK's fake stack `tests/fake_kd.c`).

```sh
/var/opt/nbt-manager/manager/nbt-manager-launcher --display-probe \
  [--window] [--show] [--id N] [--config N] [--hold S] [--gradient S] [--timeout S]
```

| Option | |
| --- | --- |
| none | EGL strings and configs only, no window |
| `--window` | KD window captioned `N` (WAL id, default 4752, 0x1000-0x7ffffff), desktop size, filled red (`glClear`, else lock surface), held `--hold S` (default 3, 0-60) |
| `--show` | also `WalControl N visible 1`, `WalControl zorder N 0`; put back at the end (`visible 0`, `zorder N N&0xffff`) |
| `--config N` | that EGL config id |
| `--gradient S` | instead of the hold, S seconds (1-60) of a moving gradient through `eglLockSurfaceKHR` at 30 fps |
| `--timeout S` | soft deadline (default 10, 1-120); a call stuck past S+5 s ends the probe |

Without `--show` nothing changes in WAL: a window is invisible by default.

Output, stdout, one line each, in this order (absent when not reached):

```
DISPLAY_PROBE 1 window=0|1 show=0|1 id=N gradient=S timeout=S
KD init <ret>
DESKTOP WxH | DESKTOP unknown; 1280x480 assumed
EGL init M.m
EGL vendor|version|apis|extensions <text>
EGL lock_surface yes|no
CONFIG <id> rgba=RGBA buffer= depth= stencil= samples= surface=0x renderable=0x caveat=0x visual= window=0|1 lock=0|1 es2=0|1
CONFIGS <n> window=<n> lock=<n>
WINDOW <id> config=<id> size=WxH surface=WxH
RED glclear|lock <ms> ms
WAL <args> -> <status>|not run
HOLD <s> s
GRADIENT <n> frames in <ms> ms, <fps> fps; frame <avg> ms avg, <max> ms max; CPU <pct>% (<bits>-bit pixels)
TRY GLES <colour> | TRY GLES <colour>: swap ok|(EGL error 0x<error>) | TRY GLES: <step> <why>
GL <renderer> | <version> | <extensions> | shader compiler 0|1, binary formats <n>
CLEANUP surface|context|window|display ok|failed
RESULT OK | STOPPED | FAILED <step>: <why> | UNAVAILABLE <why> | TIMEOUT <why> | USAGE <why>
```

| Exit | `RESULT` |
| --- | --- |
| 0 | `OK`, `STOPPED` (SIGTERM, SIGINT, SIGHUP: cleaned up) |
| 1 | `FAILED` (step `egl`, `config`, `window`, `surface`, `red`, `gradient`) |
| 2 | `UNAVAILABLE`: the libraries are absent (the x86 VM, any non-NVIDIA unit) |
| 3 | `TIMEOUT`: a call never returned; nothing cleaned up |
| 64 | `USAGE` |

A lockable config with no client API (`renderable=0x0`) never gets a window,
and no window is made visible before the driver accepted a frame. NBT_L15184A
(issue #21) has only such a config: 0.55.4 tried other ways to post a frame on
it, visible, and the GPU faulted (`PTE_FAULT`), `devg-NVRmlite` crashed and the
unit restarted. There, and when `eglSwapBuffers` refuses the locked red frame,
the probe shows red, then blue, 1.5 s each, with `glClear` on a GLES config.
The `GL` lines say what could draw a picture. The result stays `FAILED config`
or `FAILED red`: the menu draws through the lock.

Not in the ARM launcher (an unknown verb there: status 2).

## Phone link

From the unit's firmware (no unit yet). `hu-intel` (Atom) runs iDrive, the
manager and every link below; `hu-jacinto` (TI, multimedia) is reached only
over Qnet (`mmipc0`).

| | `hu-intel` | Manager |
| --- | --- | --- |
| USB | its own `io-usb` (ST ConneXt EHCI/OHCI), `/lib/libusbdi.so.2`; `vdev-medialaunch` starts drivers as on NBT EVO: any device → `/opt/mm/bin/aoap-switch` (same accessory strings), AOA → `/opt/mm/bin/devc-serusb-aoap`, iPhone → iPod driver | unchanged: same driver paths (`src/usb/driver_claim.cpp`) |
| Wi-Fi | Marvell 88W8688 (SDIO): access point only, `uap0`, 172.16.222.1/24, dnsmasq; AP firmware only: no client, no Wi-Fi Direct; up when iDrive's WLAN is (Multimedia › WLAN, coded) | listens on `uap0`; name and key from `/opt/conn/bin/uaputl sys_cfg_ssid`, `sys_cfg_wpa_passphrase`; never switches it |
| Bluetooth | Marvell on `/dev/ser2`, Harman's WICOME / SCP stack (`/opt/conn/bin/scp`): HFP, A2DP, AVRCP, SPP, MAP, PAN (PANU, coded option) | `BSS_GAP.SGBluetoothGap` `23.1` adapted for `35.0` apps + dynamic USPP `/dev/btspp0-3` ([dsi-bridge.md](dsi-bridge.md), [spp-bridge.md](spp-bridge.md)); untested on a unit |
| Ethernet | `sta0` (ENET) 160.48.199.99/25 and 169.254.199.99, or `vlan0` (VLAN 69) when coded; `mmipc0` to `hu-jacinto`; USB Ethernet adapters (ASIX, MCS7830, SMSC9500) `en5`, DHCP client | the installer's SSH, no phone link |

- The released phone app tries 172.16.222.1:8080 first: Wi-Fi needs no
  phone change.
- Logged once each: `car Wi-Fi: uap0 is not up (iDrive's WLAN is off)`;
  `car Wi-Fi: uap0 is up; its name and key were not readable (...)` (no Wi-Fi
  code, the session still listens); `car Wi-Fi ready on uap0 (name and key
  from the access point)`. Add Phone › Wi-Fi with it off: "Wi-Fi network
  unavailable", as on NBT EVO.
- Bluetooth for apps (wireless Android Auto): Manager adapts
  `BSS_GAP.SGBluetoothGap` `35.0` to the unit's `23.1` over
  `libsys_dsi_base.so.2`, pads unpadded trailing strings to 4 bytes, and
  accepts incoming `ServiceRequest` informs for app-registered SPP names (or
  the generic `SPP` while an app holds a record) via
  dynamic USPP `ServiceConnect("BtCtrl", "btsppN", ...)` (the firmware has no
  static `ExtBox` slots). `Connectivity` rejects unknown services via
  `SPP_Pending(0)` only; reverse client dispatch order is expected to deliver
  `ServiceRequest` to Manager first, which still needs physical unit testing.
  Manager's own phone-app link over Bluetooth remains unimplemented (no native
  module in the phone app; no SPP on iPhones without MFi).
- Wi-Fi for apps (`wifi`, `net`): `wifi` reads live `uap0` credentials via
  `uaputl` (ignoring NBT EVO CarPlay files) and reports Wi-Fi Direct absent; `net`
  skips `wfd0` rules so `tcp:5277@uap0+wfd0` opens `uap0` only. The driver
  includes 5 GHz tables, while `uaputl` validates 2.4 GHz only and default
  `hostapd.conf` sets `hw_mode=b`, `channel=3`; live band and phone acceptance
  need a unit.

## Enabling SSH from the installer

A first install needs SSH on. In the desktop installer choose **NBT**
as the head unit before Connect; **Enable SSH** then uses the head unit's
diagnostic service on TCP 6801 instead of the NBT EVO online activation:

- It probes `31 01 FD EE 35` (READ_FILE, read-only) at `169.254.199.99` (ENET
  `sta0`), `192.168.0.1` (USB Ethernet `en5`), or an address found on the car's
  network.
- If SSH already answers there, it only switches the connection address.
  Otherwise it sends BMW's signed `STEUERN_FIX_SDARS_TRANSPORTMODE_OFF` job
  while a second diagnostic connection rewrites `/dev/shmem/tunneling` between
  the signature check and its execution (CVE-2018-9322). The root shell starts
  `/bin/inetd` (SSH on 22, telnet on 23) and `/bin/qconn` (8000).
- The unlock lasts until the head unit restarts; nothing is written to flash.
  If the race misses, the signed job runs normally and may set
  `SDARS_TRANSPORT_MODE` to `0`.
- The final NBT software (`NBT_O16255A`) still has this diagnostic
  path; no BMW private key is needed. The phone app still uses the online
  service path only.

## Wireless log

What a first car run of a wireless app (Android Auto) shows: one line per step
from its host, NBT only (`src/process/wireless_log.cpp`), in the debug
log and as `---` notes in the app's `output.log` (Collect everything has both).
`grep 'wireless:'`; `+<ms>` counts from the host's first such line; at most 80
lines per host. Never an SSID, key or phone address.

```
wireless: +0 pf uap0:5277 added rule=0/14 filter=on   rule index/count read back from /dev/pf
wireless: +0 pf wfd0:5277 skipped (no Wi-Fi Direct)
wireless: +412 wifi uap0 up creds=ok read=35ms        or: down; creds=unread
wireless: +480 wifi uap0 ch=3 band=2.4GHz mode=Manual bss=started sec=WPA2 cipher=AES-CCMP read=60ms
wireless: +502 bt gap start 23.1 (app 35.0) ok
wireless: +503 bt gap attached 23.1                   or: detached
wireless: +510 bt spp register name=AA type=0
wireless: +530 bt spp register err=0 NONE in=20ms     23.1 GapErrorCode names
wireless: +9100 bt request svc=SPP ours=yes via=AA    every ServiceRequest; ours=no: Connectivity's
wireless: +9101 bt connect svc=AA node=btspp0 sent=ok
wireless: +9180 bt connect svc=AA err=0 NONE in=79ms  err=0: our ServiceConnect won
wireless: +9180 bt node btspp0 chr                    or: absent, file, other
wireless: +9300 spp nodes=0x01                        links present, on each change (0x00: gone)
wireless: +9301 spp open btspp0 ok chr ready=out      or: failed errno=<n>
wireless: +9800 bt inform disconnected                also request-complete, request-error
wireless: +9900 bt gap closed
```

- The last line shows where a run stopped. No `pf ... added`: `net` refused or
  not granted. `filter=off`: pf is not running, nothing blocks 5277.
  `rule=missing`: the add returned but the rule is not in the main ruleset.
- `uaputl` reads (`sys_cfg_channel`, `sys_cfg_bss_status`, `sys_cfg_protocol`,
  `sys_cfg_cipher`) run once, after the first hotspot answer; `?` = not read.
- Reads and writes on `/dev/btsppN` are the app's: its own log shows them.

## Pairing from the installer

The desktop installer (SSH over ENET) can show the pairing request and
accept the owner's answer even when the car screen is off.
x86 launcher only (ARM: status 2).

```sh
nbt-manager-launcher --pair-phone usb|wifi [--timeout S]   # 1-600, default 120
nbt-manager-launcher --pair-phone-answer <id> yes|no        # a second SSH command
```

`--pair-phone` takes the manager operation lock, starts the verified slot's
worker as `--open` does, keeps the pairing window open until the timeout and
prints, one line each:

```
PAIR_PHONE 1 method=usb|wifi timeout=S
LISTENING <address:port>          wifi: where the phone app connects
QR WIFI:T:WPA;S:<name>;P:<key>;;  wifi: the Wi-Fi code, a secret (show, never log); QR none: unreadable
WAITING <seconds left>            every 10 s
USB connect | USB ready           usb: no phone on the cable yet / one is there
PROPOSAL <id> <code|usb> <name>   a phone asks: its six digits must match the phone's
EXPIRED <id>                      that request is gone (60 s unanswered, unplugged)
RESULT PAIRED <name> | REFUSED <why> | TIMEOUT | STOPPED | FAILED <why> | UNAVAILABLE <why> | BUSY <why> | USAGE
```

`--pair-phone-answer` writes `<id> yes|no` to `/dev/shmem/nbt-manager.pair-answer`
(private) and prints `ANSWERED` (0) or `RESULT USAGE` (64); the session then
ends with its `RESULT`. SIGTERM, SIGINT, SIGHUP: `STOPPED`, window closed.

| Exit | `RESULT` |
| --- | --- |
| 0 | `PAIRED` |
| 1 | `REFUSED cancelled`, `TIMEOUT`, `STOPPED`, `FAILED` |
| 2 | `UNAVAILABLE network-unavailable` (Wi-Fi off), `connection-usb`, `-wifi`, `-off` (the phone connection setting) |
| 3 | `BUSY`: the manager in use, `usb-busy`, `phones` (an install under way) |
| 64 | `USAGE` |

Sources `src/launcher/phone_pair*.cpp`; tests `tests/test_phone_pair.py`.

## Remaining work and hardware checks

Install, start, the hold, the controller and closing ran in an emulator
(above). Manager and the menu drawing ran in the x86 VM. Neither checks the
car's display or network.

- Verify the display, camera transitions and gamepad focus on a parked unit;
  open from the phone with the camera shown (busy at once), the volume bar
  over the menu.
  See [display limits](#limits-of-the-display-integration) for phone
  requests and apps that use multiple surfaces.
- MOST/DSI, unchecked on a unit (emulator only): attach, controller
  messages, the hold, event 51 landing on the Multimedia list
  (`controller-input.md`, NBT).
- Capture shim: none, by decision ([Capture shim](#capture-shim)).
- Paths: starter package ids (`src/launcher/hmi_restart.cpp`).
- Installer Enable SSH: exercise the diagnostic-service unlock on a unit (ENET
  cable and Wi-Fi adapter), confirm ports 22/23/8000 and the connection to
  `169.254.199.99` or the adapter address.
- Phone link, unchecked on a unit: `uap0` up with iDrive's WLAN, `uaputl`'s
  output, the listener's packet-filter rule (QNX 6.5's `pf`), AOA through the
  unit's `aoap-switch`; no Bluetooth link.
- Unchecked on a unit: `/var/opt/hmi/data/rw` owned by root, not
  world-writable, on `qnx6`, not `noexec` (`nbt_hmi_check` refuses otherwise).
- The x86 Manager package omits the bundled self-test apps. Test a separately
  signed x86 app through the phone and verify launch, controls, sound and
  return to iDrive on the unit.
