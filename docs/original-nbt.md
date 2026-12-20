<!-- SPDX-License-Identifier: MPL-2.0 -->
# Original NBT (x86)

Work toward running NBT Manager on the original NBT (HU_NBT, builds `NBT_…`,
`head-unit-builds.md`). Its QNX programs, PluginApp library, capture shim
and `nbt-runner` build for it; only the plugin runs there yet.

## Rule: one platform

- Applications see the same platform on both units: one SDK release builds
  them for either, and an app that hardly touches the car (Doom, emulators)
  needs no source change.
- Unit differences stay in a few seams chosen at build time (CPU, `__X86__`),
  never in copies of a file or of a build rule.

## The unit

| | Original NBT | NBT Evo |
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
`starter.cfg`), chosen by CPU (`__X86__`). Host builds are Evo; host tests and
`nbt-verify`/`nbt-verify-release --platform ID` select the other.

- A manager takes only releases and packages of its own platform, whose
  programs are its CPU's ELF (EM_ARM, EM_386).
- Install: QNX 6.5 and the build's CPU (ARMv7 flag on ARM; any x86).
- Self test `unit.firmware` passes for the build's own unit.
- No capture shim on the original NBT (no `starter.cfg` in its profile): an
  x86 release carries none.
- `tools/package.py`, `tools/package_release.py --platform qnx6.5-x86`;
  `make release QNX_CPU=x86` passes it (`tools/build_release.py`).

## PluginApp ABI

`plugin/framework.hpp` and `plugin/plugin.cpp` pick it by CPU (`__X86__`).

| | Original NBT | NBT Evo |
| --- | --- | --- |
| Constructor | `(IDispatcher&, BasicString<char>, Bundle const&, Bundle const&)` | adds `unsigned, unsigned, RHMIInterfaceVersion` |
| Vtable | 28 entries, `onInit` 20, `onFinalize` 21 | 34, 22, 23 |
| `pluginAppInfo` | 20 bytes, no interface version | 24 bytes |
| `Parcel::~Parcel` | inline: `bmw_free` of the word at offset 0 | exported |
| `Runnable` vtable | same | same |
| Menu entry | named `applicationType` (`Multimedia`), at the menu's end | `Custom`, placed by `insertAfterFocusID` |
| Manifest `<file>` | opened as written: `{pluginDir}/libNbtManager.so` | `lib` and `.so` added: `{pluginDir}/NbtManager` |

`make_resources.py --original-nbt` writes the x86 `NbtManager.xml` (the Evo
file with each `Custom` placement replaced by `Multimedia`) and
`NbtManager.manifest` (the full library name).

## Loader

- Plugin folders: ro first, then rw; every `*.manifest` in a subfolder; a
  second plugin with the same `<name>` is dropped.
- `<type>` must be `App`.
- Plugin apps show only when the unit is coded for them: `A4A_REMOTE_APPS`,
  or `REMOTE_HMI` active, or `TERMINAL_UI`. The plugin itself is not checked.
- Unknown XML attributes are ignored; an unknown `applicationType` lands in
  Settings.

## Checked in an x86 emulator

HmiMain3D of an NBT build loads the plugin about 110 s after boot (no
acceleration): constructor, the four handlers, `onInit` answers 1. App Manager
shows under Multimedia with its icon; shortcuts 1 to 3 stay hidden with
nothing assigned, as on Evo. Pressing App Manager opens nothing (no manager
processes installed); iDrive carries on.

## Build

```sh
source "$QNX_ENV"
make qnx qnx-plugin qnx-capture qnx-runner qnx-check QNX_CPU=x86 QNX_ENV="$QNX_ENV" \
  QNX_SCREEN_LIBDIR=/path/to/unit/syslib RHMI_LIBDIR=/path/to/unit/lib
```

- `QNX_CPU=x86` (default `armle-v7`, Evo): same sources and rules, output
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
  unit's libraries (`tools/check_qnx_artifacts.py`). The test applications
  are skipped: the applications' toolchain is ARM only.

- `make vm-test QNX_CPU=x86`: the menu's redraw digests match the desktop's
  in the SDK's x86 QNX 6.5 VM (`tools/qnx65-vm`, `QNX_CPU=x86`).
- `make vm-manager-test [QNX_CPU=x86]` (`tests/vm_manager_test.sh`), both
  units: a signed release installed as the installer installs it
  (`--bootstrap-manager`, qnx6 RAM disk), `--door` started, its worker asked
  over the GUI's channel (`HELLO`, `STATUS`, `LIST`, `QUIT`), `--open` run
  headless, stopped. Key pair from `NBT_KEYS_DIR` (default
  `~/.local/share/nbt-manager/keys`), else a throwaway one. The ARM VM has no
  network stack (`io-pkt-v4`): the channel and `--open` steps are skipped
  there.

## Display (static study, no unit yet)

- NVIDIA compositor `WalServer` (`/dev/WAL`), fixed window ids: HMI 0x100,
  MAPVIEWER 0x201, BROWSER 0x300-0x331, EARLYVIDEO 0x400, VIDEO 0x41c.
  Lower z is in front.
- A client: `kdInitializeNV` (mandatory), EGL display and context,
  `kdCreateWindow` captioned with its WAL id, `eglCreateWindowSurface`, then
  visible. `/opt/sys/bin/WalControl` sets visibility, z, size (as
  `LayerManagerControl` on Evo).
- The GLES2 driver compiles no GLSL: only NVIDIA shader binaries. Pictures
  drawn by the CPU (the manager, LVGL, most apps) go through EGL lock-surface.
- Plan: a KD/EGL window on our own WAL id behind `ScreenWindow`'s seam, WAL
  placement behind `layer_manager.hpp`; hidden at once for reverse gear and
  cameras.

## Not done

Everything builds; the plugin ran in an emulator, the menu's drawing in the
x86 VM. Still Evo-only:

- Display: QNX Screen (`src/gui/screen_window.cpp`) and LayerManager
  (`src/display/`, `plugin/phone_display.cpp`); the unit needs a WAL layer
  and EGL.
- MOST/DSI: BMW's x86 DSI library, its symbols and layouts
  (`src/most/dsi_client.cpp`, `include/nbt/platform/dsi_abi.hpp`).
- Capture shim: builds; hooks Evo's `libsys_dsi_base.gpp.so.4` and its
  layouts (`include/nbt/capture/protocol.h`); left out on the original NBT.
- Paths: starter package ids (`src/launcher/hmi_restart.cpp`), Connectivity
  files, the USB phone driver (`src/usb/driver_claim.cpp`).
- Unchecked on a unit: `/var/opt/hmi/data/rw` owned by root, not
  world-writable, on `qnx6`, not `noexec` (`nbt_hmi_check` refuses otherwise).
- Self-test applications and other applications (NBT toolchain, ARM only), the
  installer and the phone app (`qnx6.5-x86`).
