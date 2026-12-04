<!-- SPDX-License-Identifier: MPL-2.0 -->
# Head unit builds

NBT Evo units run different software builds. NBT Manager reads which one a
car has and says so (`src/log/head_unit.cpp`).

## The build

- File: `/opt/sys/etc/nbt_version.txt`, first line (`NBTevo_Y21432J`, CR LF).
- Read as letters, digits, `_`, `.` and `-`, at most 47; anything else counts
  as unreadable.
- `NBTevo_…`: an NBT Evo. `NBT_…`: the original NBT (x86), which NBT Manager
  does not run on. Anything else: unknown.

Where it shows:

| Where | What |
| --- | --- |
| Crash reports | `Firmware: <build>` header (`PROTOCOL.md`, "Crash reports") |
| Debug log | `head unit: <build>` at the worker's start |
| Self test | `unit.firmware`: passes on an NBT Evo build (`self-test.md`) |

## Wi-Fi parts

| File | Marks |
| --- | --- |
| `/opt/conn/bin/wifidir_app` | Wi-Fi Direct (the phone's link) |
| `/opt/conn/data/carplay/carplay.ini` | CarPlay |

- The early software family (package versions `001_…`) has neither.
- Self test: `unit.wifi`, skipped without Wi-Fi Direct.
- Debug log, at the worker's start: `head unit Wi-Fi: …` with the start of
  the SHA-1 of `wifidir_app`, `wpa_supplicant`, `libwfdcfg.so` and
  `carplay/mdnsd` (`-` when missing). These files changed in steps (builds
  X20511I, Y21432J, Y22292I); the hashes place a Wi-Fi report on one step.
- The Wi-Fi Direct settings files are the same in every NBT Evo build; only
  the programs change.
- CarPlay: builds before X20511I offer the phone no wide screen (largest
  900x540), so CarPlay shows pillarboxed on a 1440x540 screen; X20511I and
  later add 1440x540, 1280x480 and 1180x480.

## Host tests

`NBT_TEST_CAR_ROOT` (testing builds only) is prefixed to every path above.
