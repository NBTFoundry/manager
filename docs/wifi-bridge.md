<!-- SPDX-License-Identifier: MPL-2.0 -->
# The car's Wi-Fi (capability `wifi`, bridge 1.21)

An application asks its host what a phone needs to join the car's Wi-Fi:
the CarPlay hotspot (`uap0`) or the Wi-Fi Direct group (`wfd0`). The host
reads; it never changes either network. Built for Android Auto's wireless
start, open to any application.

## Declaration

`--bridge 1.21 --bridge-optional wifi` (or `--bridge-uses`). No policy.
Shown to the driver as "phone network" ([permissions.md](permissions.md)).

## Channel

`NBT_WIFI_FD=17`: datagrams (`include/nbt/wifi_wire.h`, the SDK's
`nbt::app::Wifi`). Header: version 1, kind, network (0 hotspot, 1 Wi-Fi
Direct), argument.

| Application | Host's answer |
| --- | --- |
| `01` ASK: network | `81` AP: argument 1 up (the interface has an address) or 0; SSID, 0-2 passphrases, BSSID, IPv4 address, interface name |

## Host

- Address and BSSID: the interface's own, read when asked.
- Hotspot on Evo: SSID and passphrase from `iap2.cfg`'s `[WiFi]` section, then
  `iap2_Wifi.cfg`'s when it differs (an older one the car may still run).
- Hotspot on the original NBT (`qnx6.5-x86`): when `uap0` is up, the live SSID
  and WPA passphrase read through `/opt/conn/bin/uaputl` (`sys_cfg_ssid`,
  `sys_cfg_wpa_passphrase`); never reads Evo's `iap2.cfg` files.
- Wi-Fi Direct on Evo: the group as the worker last brought it up
  (`/dev/shmem/nbt-wfd-live`, 0600), else `WFDPass.conf` and the name from
  the CarPlay configurations or persistency.
- Wi-Fi Direct on the original NBT: absent (`up = 0`, empty name and no
  passphrases); `net` skips `wfd0` rules on that unit so `tcp:5277@uap0+wfd0`
  opens `uap0` only.
- Logged once per network: up or down, whether the name is known, how many
  passphrases. Passphrases are never logged.

## Tests

`tests/test_app_host.py` (`wifi`); `tests/test_bridge.cpp`; fuzz target
`wifi-wire`.

## Paired-phone hint

At user launch Manager 0.30.0 and later also supplies `NBT_WIFI_PHONE_COUNT=0..4`
to applications granted `wifi`. It counts Manager pairings known to use Wi-Fi,
including legacy pairings. A USB-only pairing starts at zero and is counted after
its first verified Wi-Fi inventory read. It contains no phone identifiers.
The value is a launch snapshot; older managers and unreadable metadata omit it.
Applications should preserve their historical default when absent. This hint
chooses application defaults only: Manager listens over both available transports.
