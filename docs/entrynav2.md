<!-- SPDX-License-Identifier: MPL-2.0 -->
# EntryNav2 (Linux)

NBT Manager on the EntryNav2: a Linux head unit. In progress: the plugin runs in the unit's
own software in an emulator; nothing has run on a unit and no release carries it.

## The unit

| | EntryNav2 | NBT EVO |
| --- | --- | --- |
| CPU | ARMv7, hard-float calls | ARMv7, soft-float calls |
| System | Linux 3.12, glibc 2.15, systemd | QNX 6.5.0 SP1 |
| Graphics | Wayland, LayerManager, OpenGL ES 2 | QNX Screen, LayerManager, OpenGL ES 2 |
| Plugin folder | `/opt/hmi/data/ro/Plugins` (read-only system partition) | `/opt/hmi/ID5/data/ro/Plugins` |
| Data partition | `/var/local/data`, no programs may run from it | `/var/opt` |
| iDrive | `HmiMain3D`, root, restarted by systemd | `HMI`, root |

Build macro: `NBT_ENTRYNAV2` (`linux.mk`), as `__X86__` names the NBT.

## Files

- The plugin alone is on the system partition, with an empty folder,
  `/var/opt/nbt-manager`.
- Everything else is in `/var/local/data/nbt-manager`. As iDrive loads the
  plugin, it mounts that folder at `/var/opt/nbt-manager`, where programs may
  run (`plugin/unit_storage.cpp`). Paths are then those of the other units.
- The folder must be root's own, writable by root alone; otherwise the plugin mounts nothing.

## Plugin

- BMW's framework has the NBT EVO's interface: same virtual functions, same
  `PluginAppInfo`, `pluginAppInfo` version 1 (`plugin/framework.hpp`).
- Linked against stubs made from the names in `plugin/framework/*.syms`; no file of the unit
  is needed.
- The unit's loader ends the process, without a word, on a library without the hard-float
  attribute: `crtS.o` of the toolchain's Linux target carries it and is linked first.
- `pluginSpawn` uses `vfork` and `exec`: glibc 2.15's `posix_spawn` reports success for a
  program that did not start.

## Build and check

```sh
make linux-plugin NBT_TOOLCHAIN=<toolchain with the Linux target>
```

The result is `build/entrynav2/NbtManager`. `build/entrynav2/plugin-host` loads it into the
unit's own framework libraries in an emulator: created, started, activated by its menu entry,
stopped and unloaded, twice.
