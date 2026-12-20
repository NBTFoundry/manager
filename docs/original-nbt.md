<!-- SPDX-License-Identifier: MPL-2.0 -->
# Original NBT (x86)

Work toward running NBT Manager on the original NBT (HU_NBT, builds `NBT_…`,
`head-unit-builds.md`). Today only the PluginApp library builds for it.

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
processes for x86 yet); iDrive carries on.

## Build

```sh
source "$QNX_ENV"
make qnx-x86-plugin RHMI_X86_LIBDIR=/path/to/original-nbt/libraries
```

- Output: `build/x86/NbtManager/` (library, manifest, XML, text and image
  databases).
- `RHMI_X86_LIBDIR`: the unit's `libAppFramework.A.so` and
  `libCoreFramework.A.so`, for linking only.
- Toolchain: QNX 6.5.0 SP1 with its x86 target (`qcc -Vgcc_ntox86`, binutils
  `ntox86-*`). Links `libcpp-ne.so.4` and `libc.so.3`, with both DT_HASH and
  DT_GNU_HASH.

## Not done

Everything past the plugin: the manager's processes for x86, the window (WAL
layer and EGL in place of QNX Screen), MOST/DSI, the capture shim, the
installer.
