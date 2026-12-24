<!-- SPDX-License-Identifier: MPL-2.0 -->
# EntryNav2 (Linux)

NBT Manager on the EntryNav2: a Linux head unit. In progress: installed, started and used by a
phone in the unit's own software in an emulator, its menu and applications on the screen and moved
with the controller; nothing has run on a unit.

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
  run (`src/storage/unit_storage.cpp`), and links `/dev/shmem` to `/dev/shm`.
  Paths are then those of the other units.
- `--bootstrap-manager` does the same at the installation and makes both folders: the
  installer only makes `/` writable before and read-only after.
- While iDrive runs the plugin just replaced, Linux refuses read-only (`/ is busy`): the
  system is read-only again from the restart that loads the new one.
- The applications' files folders are in `/var/local/data/nbt-files`, where nothing can run.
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

- It counts its starts in `plugin-starts`, forgotten after two minutes or when iDrive stops
  it. After three that iDrive did not survive, the next start goes without the plugin's work,
  then one more is tried. A start after the unit restarted counts half (a short drive looks the
  same): it takes six of those in a row.

## Manager

| | EntryNav2 |
| --- | --- |
| Platform | `linux3.12-armv7hf` (`src/platform/unit.cpp`): its own releases, never another unit's |
| Applications | Its own, or the NBT EVO's when nbt-runner runs them (capability `runner`) |
| Programs | Hard-float ARM (`e_flags` 0x400); modules and guests are soft-float, as on the NBT EVO |
| Packet filter | iptables; one chain of ours per label (`src/worker/iptables.cpp`), since the kernel has no rule comments. iDrive's own rules stay as they are |
| Phone's Wi-Fi | `wlan0`, iDrive's access point; an application's `uap0` ports open there. Its name and passphrase, for the pairing code, come from `/tmp/wland/ap.conf`, the hostapd configuration iDrive's Wi-Fi service writes (`src/worker/access_point.cpp`) |
| Phone's USB | Not reached: **Add phone** and **Connection** offer Wi-Fi alone (`usbPhones`) |
| MENU, OPTION | iDrive has them too, as on the NBT: either closes the manager. Holding the knob on an application, then a push without moving it, opens its settings (`src/gui/app_menu.cpp`) |
| Head unit restart, system log | `systemctl reboot`, `journalctl -b` |
| Window | A Wayland surface with buffers in shared memory (`src/display/screen_wayland.cpp`), placed by LayerManager as on the NBT EVO; iDrive's own surface is 0 there, 256 on the NBT EVO |
| Is a window there | `LayerManagerControl get surfaces`, never `get surface <id>`: the unit's `libwlxs-genivi.so` follows a null pointer when asked for the statistics of a surface whose window has just closed (`control_surface_send_stats`), and the compositor and iDrive end |
| Controller | MOST through `vmostd` ([controller-input.md](controller-input.md#vmostd)) |
| Applications' windows | nbt-runner's: a Wayland surface with OpenGL ES 2 (the SDK's `src/video_wayland.cpp`), LayerManager surface 1291 |
| Sound | The mixer, on the unit's ALSA name `entertainment` (the car's music channels); the car's own audio connections are not asked for yet |
| Car data | As on the NBT EVO, from the plugin |
| Diagnostics, head-up display | As on the NBT EVO: modules and guests reach them through nbt-runner (bridge 1.26) |
| Not written yet | The car's volume, touch, USB phones and gamepads, the microphone, restarting iDrive alone |

The NBT EVO's packages that declare `runner` start unchanged. One that is a QNX program itself is
refused at the upload ("this application is for another head unit"): it needs a module build.

## Build and check

```sh
make linux NBT_TOOLCHAIN=<toolchain with the Linux target>
```

The programs and `NbtManager` are in `build/entrynav2`. `tools/package_release.py --platform
linux3.12-armv7hf` signs them as a release; CI's is `nbt-manager-<version>-entrynav2.nbtr`
(`.github/workflows/release.yml`), without the self test's applications. In the unit's system in an emulator:

- `plugin-host` loads the plugin into BMW's framework libraries: created, started, activated by
  its menu entry, stopped and unloaded; `NBT_HOST_CRASH` ends it as a crashing iDrive.
- `vm-manager-probe` asks the worker what the car's screen would: a session, a phone paired, its
  package approved, the application started and stopped.
