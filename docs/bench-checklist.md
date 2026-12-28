<!-- SPDX-License-Identifier: MPL-2.0 -->
# Bench checklist

The order in which to validate NBT Manager on a bench unit: each step relies
on the ones before it. Record the
firmware version, the unit, the date and the result of every step. Stop at the
first failure; a later step's result means little when an earlier one failed.

Destructive steps (power loss, interrupted updates) run only on a bench unit or
isolated storage, never on a car someone relies on.

## Debug log

The GUI, the worker and the iDrive plugin write to one debug log when, and only
when, `/var/opt/nbt-manager/manager/debug.log` exists:

```sh
touch /var/opt/nbt-manager/manager/debug.log
chmod 600 /var/opt/nbt-manager/manager/debug.log   # not group or world writable
tail -f /var/opt/nbt-manager/manager/debug.log     # or copy it off the unit
rm /var/opt/nbt-manager/manager/debug.log           # switches logging off again
```

- Create it as the owner of `/var/opt/nbt-manager`. A file with the wrong owner,
  mode, type or link count is ignored.
- Lines look like `812.345 gui[4711] screen apps -> settings`: seconds since boot,
  component (`gui`, `worker`, `plugin`), process id, message.
- The GUI and worker open the log when they start. The plugin checks for it each
  time the menu entry is selected.
- At 128 KiB the file moves to `debug.log.1`, replacing the previous one, so at
  most about 256 KiB is kept.
- The log never contains the pairing token, a package digest being approved or
  package contents. It does contain application names, versions, worker
  messages, the session address and the Host header of refused HTTP requests.
- The plugin also reports errors to the system log (`sloginfo | grep NbtManager`).

Reset between runs with `rm debug.log debug.log.1; touch debug.log; chmod 600 debug.log`.

## 1. Platform

| Check | Expected |
| --- | --- |
| `ls -ld /var/opt/nbt-manager` after setup | Directory owned by the manager's user, mode `700`, on a `qnx6` filesystem mounted read-write and executable |
| `ls -l /dev/urandom` | Present and readable |
| `ls -l /lib/libstdc++.so.6 /usr/lib/libstdc++.so.6` | A readable GNU C++ runtime is present; record its version and checksum with `tools/car_inventory.sh` |
| Start the manager, then `pidin mem` | The manager starts and its GUI/worker mappings include `libstdc++.so.6`; stop if it is missing or incompatible |
| `ifconfig uap0` (and `wfd0`) with a phone connected to the head unit's Wi-Fi | An IPv4 address; note it |
| Screen display size and format | The GUI draws at least 640x240 in an RGBX8888 window of the panel's size; note the real size |

## 2. Plugin and launch

| Action | Expected | Log |
| --- | --- | --- |
| Boot with the plugin installed | "App Manager" entry in the iDrive menu; no HMI crash | — |
| Select the entry | The manager window appears within a few seconds | `plugin ... entry selected; manager not running`, `plugin ... hold phase 1: spawn hold`, `gui ... start slot 0`, `gui ... worker started`, `worker ... start` |
| Select the entry again while it is shown | No second window | `plugin ... entry selected; manager running` |
| `pidin` | One launcher, one GUI (`gui`) and one worker (`worker`) from the active slot | — |
| Boot, wait a minute (debug log on) | The plugin reads iDrive's language (car data `vehicle.language`); iDrive stays responsive | `plugin ... iDrive language <n>`: record `n` with iDrive's language setting |
| Select the entry | The manager shows iDrive's language when it has it (README.md, "Languages"), English otherwise | `gui ... language auto, iDrive <n>, shown <code>` |
| Change iDrive's language, with the manager closed and then open | The manager follows (open: within two seconds) | `plugin ... iDrive language <m>`, `gui ... iDrive language <m>; shown <code>` |
| Settings > Display > Language, a language; reopen; then Automatic | Shown at once and kept; Automatic follows iDrive again | `gui ... language <code>` |
| No `iDrive language` line after two minutes | Record it: car data did not answer. Automatic shows English; a language chosen in Settings > Display > Language still applies | — |
| Open the manager (debug log on) | BMW: the selected row filled red on a black page; MINI: a solid blue bar; Supra: an orange-red glow line. Compare with iDrive's own cursor and record a mismatch | `gui ... theme auto, car <bmw\|mini\|supra\|unknown>, shown <code>`: record the make and whether `carplay.ini` exists |
| Settings > Display > Theme, another make; then Automatic | Shown within a second and kept; Automatic gives the car's make back; the phone app follows after its next connection | `gui ... theme <code>, car ..., shown <code>` |
| `ls -l /dev/shmem/nbt-manager.language` | Owned by the HMI's user, mode `600` | — |

## 3. Controller input

| Action | Expected | Log |
| --- | --- | --- |
| Open the manager | Input works, no preview countdown | `gui ... controller config absent; defaults`, `gui ... controller input started`, `gui ... MOST attached; registering client`, `gui ... MOST client <n>; controls registered for 7 instances` |
| (same opening) | The FBlocks present in the car are logged once; keep these lines, they tell which MOST functions in `docs/most-functions.tsv` this car can answer | `gui ... MOST registry: <n> entries, FBlock key/first word in hex`, then `MOST registry 1-16: E501/xxxx ...` lines. None at all means the Registry attribute did not arrive (note it) |
| Rotate one detent each way | Focus moves down (clockwise) and up | `input down`, `input up` |
| In Icons and List, focus the header view switch, turn clockwise, then counterclockwise | Focus moves right to the settings cog, then left to the view switch | `input down`, `input up` |
| In an install review, turn counterclockwise, then clockwise | Focus starts on Cancel, moves left to Install, then right to Cancel; pushing Cancel rejects the package | `input up`, `input down`, `input select` |
| Push, tilt up/down, tilt left, BACK | Select, up/down, back, back | `input select`, `input up`/`down`, `input back` |
| Hold the push on an app in Icons and List, turn, then push again | The picked entry uses amber, and both views show the saved order on reopening. BACK during a move restores its starting position. | `input select`, `input release` |
| Press and release OPTION, then try holding OPTION on a running app | A short press opens its settings. A hold stops the focused app. | `input option`, `input option release` |
| Choose **Reset apps order** in Settings | Both views show the installed apps in A–Z order | — |
| MENU | The manager closes; iDrive's main menu opens | `input menu`, `gui ... exit (closed by the user), status 0` |
| Older CCS controller (if present) | Same mapping | same |
| Wrong controller or keys | Find the instance and key slots (NBT-AAD's `NBT_MOST_LOG` capture shows them) and set them in `manager/controller.conf` (see `config/controller.conf.example`) | `controller config applied` |
| Invalid `controller.conf` | Defaults apply; the application list shows "Controller config invalid; defaults used" | `controller config invalid; defaults` |
| `DSI library not loaded` or `symbols missing` | The GUI is only a preview: record the library path and firmware | — |
| Confirm the loaded library is `libsys_dsi_colibry.gpp.so.8`, then use the controller | The `.gpp` DSI ABI loads, registration succeeds and every mapped input works | `gui ... controller input started`, `gui ... MOST attached; registering client`, input lines above |

## 4. iDrive focus hold

| Action | Expected | Log |
| --- | --- | --- |
| Turn and push the knob in the manager | Nothing happens in iDrive underneath | `plugin ... blank state focus 1` |
| BACK on the manager's top screen | The manager handles it; iDrive stays on the blank state | `plugin ... parent state focus 1`, then `hold` |
| NAV, MEDIA, a Check Control warning, reverse camera | The manager closes (or hides during an installation) and iDrive shows its screen | `plugin ... aside`, `gui ... iDrive signal aside; the manager on the panel for <s> s; closing` |
| The same, then read the log | One line says what iDrive went to and why: `driver key` for NAV or MEDIA, `car: ...` for reverse, `unasked` for a warning; the screen numbers and names of this firmware | `plugin ... focus lost (<cause>): manager held <s> s; screen <ours> -> <iDrive's> ...` |
| Drive off with the manager or an application on screen (a market with iDrive's moving-car lock for apps) | If iDrive takes the screen: `unasked`, the speed, and the screen it went to (the entry's list, 20, would fit the lock) | `plugin ... focus lost (unasked): ... speed <n>` |
| Same during an installation, then select the entry | The window hides, then comes back | `gui ... iDrive signal aside`, `plugin ... show`, `gui ... iDrive signal show` |
| Leave the manager by any means | iDrive returns to the list holding the entry | `plugin ... release` |
| Open a popup, then select the entry | At most four retries, then iDrive is left alone | repeated `hold` |

With an application declaring `hold`, `car-data` and `net` (Android Auto,
[app-bridge.md](app-bridge.md) components 5-7), the manager closed:

| Action | Expected | Log |
| --- | --- | --- |
| The application asks for the hold (Android Auto on screen) | iDrive goes to the blank state; the knob does nothing in iDrive underneath | `host <app>: hold request hold`, `plugin ... application hold <app>: open hold`, then `held` |
| With `controller` too (bridge 1.15): turn, push, tilt, BACK, MENU while it holds | The application follows each one; after `aside` it gets nothing, and a key held across `aside` does nothing when it holds again | `host <app>: on screen, iDrive held`, `host <app>: off screen` |
| Touch a favourite key (`peek`) | iDrive's favourites bar shows over the application; nothing is re-asserted | `host <app>: hold request peek` |
| MENU, NAV, reverse, a Check Control warning | The application is told `aside` (it decides what to do) | `plugin ... application hold <app>: aside` |
| Select the manager's entry while an application holds | The manager takes the hold; the application is told `aside` | `application hold <app>: aside`, then the manager's `hold` |
| The application ends or releases | iDrive returns to the list holding the entry | `plugin ... application hold <app>: release` |
| A declared car-data name (gear, day/night) changes | `/dev/shmem/nbt-bridge1-cds-<name>` gets the value | `plugin ... car data <name>` (first value) |
| `pfctl -s rules` while it runs, and after | `nbt-app-<app>` rules for its ports while it runs, none after | `host <app>: packet filter open for ...` |

## 5. Pairing

| Action | Expected | Log |
| --- | --- | --- |
| Application, then "Update from phone" | QR screen with "Closes in 60 s" counting down | `gui ... screen app -> pairing`, `worker ... session for <app> listening on <address>:8080` |
| Wait 60 s | Session cancelled: "Timed out; no package received" | `gui ... screen pairing -> app: Timed out; no package received`, `worker ... command CANCEL` |
| Scan the QR code with a phone on the head unit's Wi-Fi | The upload page opens; the head unit shows "Phone connected" and stops counting | `worker ... http upload page served`, `worker ... upload page opened`, `gui ... phone opened the upload page` |
| Open the link again after cancelling | "This link has expired" | `worker` has no listener: the phone reports a connection error, or `http page refused` while another session is open |
| Address in the QR differs from `ifconfig` | Record it; check `SESSION_INTERFACE` | `http ... refused (host ...)` shows what the phone used |

## 6. Install, update and rollback

Use the test application (`apps/test`, `TEST v1 - native` / `TEST v2 - native`) provisioned
as described in `README.md`; `test-runner` is the same application run by `nbt-runner`
(`TEST v1 - runner`).

| Action | Expected | Log |
| --- | --- | --- |
| Upload `test-v2.nbt` from the phone | Review screen: application, versions, sequence, SHA-256 | `worker ... http upload started (<n> bytes)`, `http upload of <n> bytes verified`, `state verified` |
| Compare the digest with `sha256sum test-v2.nbt` | Equal | — |
| Install, Yes | Progress, health check, "Update installed"; `TEST v2 - native` runs | `worker ... command APPROVE`, `state installing: ...`, `state installed: Update installed` |
| Upload a package signed with another key | "Upload rejected" | `http upload of <n> bytes failed verification` |
| Add a developer key from the phone (Developer keys) | "Add developer key <name>?" with the fingerprint the phone shows; Yes: "Developer key added" | `command PHONE YES ...` |
| Upload a new application signed with that key | Review shows "Developer key: <name>"; it installs | `state verified`, `state installed` |
| Remove the key from the phone, then upload an update of that application | It still runs; the update fails: "signing key removed from this car" | `state failed: Package rejected: ...` |
| Install a v3 whose executable exits at once | "Update failed; previous application restored"; v2 runs again | `state failed: Update failed; previous application restored` |
| Install an older sequence | Refused unless "Install as recovery" is chosen | — |
| Reject on the review screen | Upload discarded; the phone shows "Cancelled in iDrive." | `command CANCEL`, `state idle: Session closed` |
| Watch the phone during each of the above | It follows: "Verified. Review and approve it in iDrive.", "Installing: ...", then "Installed." or "Failed: ..." | — |
| Let a verified session reach 10 minutes | The phone shows "Session expired. Scan the code again." | `state idle: Session expired` |
| Update the manager to an `NBTRLS3` release (installer, once) | `manager/slots/<n>/runner` beside `gui` and `worker` | `nbt-verify-release` prints `format=NBTRLS3` |
| Install an application built without the QNX SDP (a module, then a guest) | Health check passes; it runs as before | application log: `runner` lines, then the application's own |
| Its log after a start | The runner names the payload and its ABI; no `needs runtime` line | `nbt-runner ... app` stage, `application ended, status 0` at stop |
| Install `test-runner-v1.nbt`, then `v2`, then `v3-broken` from the phone | A new application, then "Update installed" (`TEST v2 - runner`), then "Update failed; previous application restored" | application log: `[test] test v2 (runner)`; for v3 `failing on purpose after 5 s`, `application ended, status 1` |

## 7. Interruption and recovery

| Action | Expected |
| --- | --- |
| Kill the worker process during the health check | The GUI restarts it; the next start restores the previous executable if needed; the log shows the recovery |
| Update an application twice; share the Manager log | No `tx-*` folder stays in `state/<app>` (each update used to leave the previous executable there for good); on a car updated from 0.13.0 or older the log says `storage: N previous version(s) of <app> removed` once, and its `storage` line shows the room back |
| Kill the worker while the GUI is idle | The GUI reports the failure and starts a replacement without a new launcher |
| Kill the GUI while it holds focus | The launcher restarts it with backoff; the plugin releases the hold within its liveness bound; `manager/crash.gui` is reported after a fatal signal |
| Kill the GUI while hidden during an installation | The launcher restarts it; the installation finishes or is restored; the next open shows the result |
| Start the test application, then on the phone set its **Crash on purpose** to `fault` (and later `hang`); then the car's page, Crash reports | A report for it, newest first; opening it shows `Ended: ended by signal 11 (SIGSEGV, ...)`, its last output, and the system log's fault lines (record whether the dumper's `run fault pid` line for it is there); Share sends the file; Clear empties the list |
| Kill the GUI with `kill -SEGV` | Also a report of NBT Manager: `Ended: manager GUI terminated by signal 11`, the GUI's crash record |
| Fill the storage, then upload | The upload fails cleanly; nothing installed; the log shows the failure |
| Manager update and interrupted manager update | As in `docs/manager-release.md`: the known-good slot stays active until the new one is healthy |
| Interrupted initial setup | Setup resumes or fails closed; OEM files unchanged |
| Power loss during an installation (isolated storage only) | After boot, either the old or the new version is installed and healthy, never neither |

## 8. Repetition

| Action | Expected |
| --- | --- |
| Open and close the manager 20 times | Input keeps working; no growing number of processes; HMI controller handling normal afterwards |
| Same with `release=1` in `controller.conf` | Each exit logs `MOST controls released` and `controller release done` (not `timed out`); iDrive's own controller handling is unaffected; the next open receives input. Keep `release=0` if anything differs |
| Disconnect and reconnect the MOST link (if possible) | `MOST detached`, then `MOST attached` and registration again |
| Leave the manager idle for two minutes | It closes: `gui ... exit (idle)` |

## 9. Applications' files

With an application declaring `files` ([files-bridge.md](files-bridge.md)) and
the debug log on:

| Action | Expected |
| --- | --- |
| Before anything: `ls -ld /mnt/share`, `df /mnt/share`, `mount` | `/mnt/share` is a writable, persistent volume (qnx6), not used by iDrive in a way the manager's folder could disturb; record its free space. If it is not, stop and choose another folder (`FilesRoot::location`) |
| Start the application | `/mnt/share/nbt-manager` and `files/<app>` exist, mode 0700; the application's log shows its `NBT_FILES_DIR` |
| Send a file from the phone, then list it | Stored, listed on the phone and in Settings > Files; nothing left in `staging/` |
| Two gamepads (both USB ports, or a hub; e.g. a DualShock 4 and an Xbox pad) | Settings > Status lists `Gamepad 1: ...` and `Gamepad 2: ...`; a DualShock 4 lights blue as pad 1, red as pad 2; either pad moves the menus; in an emulator declaring bridge 1.23, pad 2 plays player 2; unplug pad 1: pad 2 keeps playing player 2 and `Gamepad 2 unplugged` never shows; plug it again: it is pad 1 again |
| Plug a FAT32 USB stick with matching files, with a gamepad plugged in too | It mounts as `/mnt/umass…`; Import from a USB stick lists the files; the gamepad keeps working |
| Import all, including a file of several hundred MB | The progress bar advances; the GUI stays responsive; no watchdog report (`wd_*` in `/mnt/quota/sys`); the files are complete (compare sizes) |
| Pull the stick during an import | The import stops with "the stick could not be read" or "a file changed"; no partial file in `files/<app>`; the worker keeps running |
| Fill the quota | The phone and the car both refuse with the quota reason |
| Restart the head unit | The files are still there |
| Uninstall the application | `files/<app>` is gone |

## 10. Start with the car

With the debug log on and the test application installed
([PROTOCOL.md](../PROTOCOL.md), "Autostart"):

| Action | Expected |
| --- | --- |
| OPTION on the application; select **Start with the car** | The row reads "on"; `state/<app>/autostart` holds `enabled=1` |
| Switch the car off, wait for the head unit to sleep, start it again | About 25 s after iDrive's menu appears the application runs (its status label in the manager's menu) without the manager's screen opening; the debug log shows `launcher spawn begin (--autostart)` once |
| Restart iDrive only (Settings > Maintenance > Status, or `OnOffDSICommander appreset`) | No second automatic start: `/dev/shmem/nbt-manager.autostart` is still there |
| Install a test package that fails its start, with the row on; reboot three times | The fourth boot starts nothing; the page says it is paused; starting it once by hand resumes it |
| Stage a manager update and reboot while it is pending | The automatic start runs with the previous, known-good worker; the update stays pending |
| Open the manager within 20 s of a boot, leave it open | The application still starts: `autostart: the manager is open; its worker starts the applications`, then the worker's `autostart: handed over` |
| Update NBT Manager within 20 s of a boot | The application starts only after the new manager's health check (`setup manager: ... ms` without `(on trial)`) |

### App shortcut

After "Restart iDrive" for the plugin with the three entries:

| Action | Expected |
| --- | --- |
| Media list, nothing assigned | Only **App Manager**: the debug log has `App shortcut entries shown: none` (0.16 and earlier: **App shortcut 1**, **2** and **3** always shown) |
| An application assigned to App shortcut 1 | Within a second its entry shows after **App Manager** (`App shortcut entries shown: 1`), with the icon and preview; its name after the head unit restarts |
| Choose **App shortcut 1** in the Media list | `App shortcut 1 pressed` in the debug log (up to 0.16 no press reached the plugin: actions 3 and 4 had the ids of two models); the `App shortcut 1: state focus` and `visible` lines say what iDrive sent for the entry |
| Highlight **App shortcut 1**, hold a favourite button | iDrive stores it (no "unable to save") |
| The button with nothing assigned | The manager opens (`App shortcut 1 pressed`, `shortcut 1: the manager opens`) |
| Settings › App shortcuts | The three entries with their applications ("none" when empty); an entry's page lists No application, every application (one on another entry says which), Move up, Move down; choosing an application used elsewhere swaps the two; `manager/shortcuts` follows (`App shortcuts: a \| b \| c` in the debug log) |
| BACK after a change | **Restart head unit?** at once, with "The App shortcut entries take their applications' names", **Later** focused. Later: back to the sections, nothing in iDrive's folder changes. Restart: `SETUP NAMES`, then the restart dialog; after the restart the entries bear their applications' names ("Android Auto" for android-auto). Leaving without a change asks nothing |
| Next opening with names not applied | The list asks **Restart head unit?** at once (SETUP's `names`); Settings › Maintenance › Tools › Restart head unit also applies them |
| Plugin log after a restart that changed visibility | `App shortcut entries shown: ...`; no `iDrive stopped while their visibility changed` line (two in a row turn hiding off: all entries shown) |
| The button, the application stopped | The manager opens on "Starting <app>..." with a spinner, never its list, and starts it (`App shortcut: starting <app>`) |
| The button, Android Auto running behind iDrive (after a camera, a warning, the phone's exit) | Android Auto comes back; the manager does not open (`shortcut 1: android-auto asked to come back`, the host's `show forwarded`) |
| The button with the manager already open | The same, through the open session's worker (`its worker takes the press`) |

## 11. MOST subscriptions and parameter capture (A1/A3/B3/B4)

Record the firmware, manager commit, monitor package
digest, date and operator. Use an isolated bench first. Keep raw logs in private
storage outside the repository; messages can contain VIN and positions. Publish
only reviewed facts and addresses. The recorder exits before its private log
reaches 16 MiB; retrieve and rename it before restarting for another run.

`apps/test` does not consume the raw bridge. Use `apps/most-monitor`, built as
`build/most-monitor` on the host and `build/most-monitor-qnx` by `qnx`.
Provision it as a separate application following [README](../README.md), with
its own local profile and public key. The manager gives it the usual readiness
and lease arguments. It heartbeats in `NBT_LAUNCH=check` without touching MOST;
a user launch records to `$NBT_DATA_DIR/most-capture.log` (private, append-only).
It opens no second DSI connection itself and takes no controller controls.
Logs use monotonic milliseconds, with STATE, REGISTRY, NODE, MESSAGE and RESULT
lines. MESSAGE retains source, destination, op, tag, drop count and all bytes.

Build after sourcing the QNX 6.5 environment, with the local target libraries:

```sh
nice make -j $(nproc) qnx qnx-check stack-report \
  QNX_SCREEN_LIBDIR=/path/to/screen RHMI_LIBDIR=/path/to/framework
python3 tools/package.py --app most-monitor --version passive --sequence 1 \
  --compat your-target-id --key /private/monitor.pem \
  --bridge 1.5 --bridge-uses most --bridge-most 'rx:*.*.*' \
  --output /private/monitor-passive.nbt build/most-monitor-qnx
```

Increment sequences for each package. Approve installations locally. Do not
add `sub` until the passive and one-Get runs have been recorded.

| Step | Action and evidence to retain |
| --- | --- |
| A1.1 | Launch the passive monitor. Save STATE's own address and every NODE entry. Transcribe reviewed FBlock/instance/address facts to `docs/car-registry.md`, stating firmware and capture reference. Empty or stale REGISTRY is a failure to investigate, not evidence of absent FBlocks. |
| A1.2 | Keep it running and open the manager GUI's controller client. Turn/push/back: record whether the monitor and GUI both receive E5 input. Check Vehicle 05/00 functions 621 and 228 with **no ctl**. Save both clients' own addresses from logs; compare them with the static per-client-address finding. |
| A1.3 | Stop it. Sign a second package with `rx:*.*.*,tx:05.00.621` and `--setting 'get|Get once|speed|off,speed'`. On user launch, after link and a Vehicle registry entry, the monitor sends exactly one empty op-1 Get to 05/00/621. Retain GET, RESULT and the reply's complete source/destination. `gear` selects 228 instead, requiring `tx:05.00.228` and `--setting 'get|Get once|gear|off,gear'`. No retry is automatic. |
| A1.4 | Exit the application, reopen it and reopen the GUI. Record controller operation and any change in status routing. If device-control cleanup needs testing, use a separate signed policy with one explicitly recorded ctl key; the passive run cannot establish cleanup of controls it never registered. |
| A3.1 | Choose a property from this car's registry that iDrive does not display. First trace its payload and verify that Get/notification is harmless. Sign a bridge-1.2 package with `rx:*.*.*,sub:FB.II.FFF` for that concrete property. Record Set/initial-Status timing with external instrumentation if needed; an absence of initial Status determines whether the host needs a one-Get fallback. Do not treat host SENT as FBlock acknowledgement. |
| A3.2 | Change the property's physical state. Check Status data while subscribed; stop the app and check that its per-client notification stops. A second, passive monitor can observe traffic only if A1 established that routing supports it. Keep iDrive's speed/gear displays operating during and after the test. |
| A3.3 | Reconnect the link, then remove/reintroduce the chosen FBlock on an isolated bench. Check re-subscription, no send before registry presence and recovery of Status. Repeat with an abrupt host death; record whether server cleanup removes remote entries. |

Use the same fixed B4 script for passive, Get and subscription runs. Mark each
action's time in a separate private note against the recorder's monotonic clock:

1. Stationary, parking brake on, record 10 seconds of baseline.
2. Record each available ignition/terminal state, 5 seconds per state.
3. With the vehicle stationary and secured, select park/neutral/reverse as
   available; hold each 5 seconds. Record the selected state explicitly.
4. Turn volume up three steps, down three; turn the controller three steps
   each way, push/release, BACK and MENU, with 2-second gaps.
5. Toggle available exterior lights, recording exact switch states.
6. For speed, use a simulator/roller bench, or have a passenger operate the
   recorder during a safe drive. Record stationary and known stable speeds.
   The driver must not operate test controls or logs.
7. Return to the baseline, stop the monitor, verify iDrive operation and copy
   the capture to private storage. Any dropped count qualifies the coverage.

Match actions to the reviewed layouts in [most-params.md](most-params.md).
Record byte order, offsets, invalid sentinels, scaling and enum values only
where captures establish them. Add the private capture reference and change
`car_confirmed` only for individually checked rows. Only these observations
can settle A1, A3 and B4; a host test or a QNX build cannot.

## 11b. Self test

Settings › Maintenance › Self test ([self-test.md](self-test.md)); the debug log has one
`self test: <group>.<check> pass|FAIL|skip <detail>` line per check.

| Action | Expected |
| --- | --- |
| First run after an update | `self test: manager-selftest... installed` three times; each form's colour bars on the panel; none listed on the menu or the phone |
| The native program's run | Its bars stay while it asks the car ("ASKING THE CAR n/11", up to 25 s); `policy` `refused`; `diag` names the path (`gateway` or `MOST tunnel`); `obd` and `codes` answered; `units` lists who answers (`yes 18 29; no 13 19 10 40 60`): on the MOST tunnel, 19 (transfer case) or 29 (DSC) among the yes means xDrive data with nothing in the OBD port |
| The run | "Next: colour bars and a rising tone" › Continue once, before the native program; then the three forms follow one another with nothing to press, the manager's screen between them for about a second |
| The module's run | A tone rising for 3 s, without a click or a break (with an application's service playing, both heard); TURN, then PUSH, then TAP HERE, then SWIPE TO THE RIGHT (BACK skips each prompt) |
| The run started on the car, the phone's Self test panel open (nothing tapped) | `phone` is `published, the phone answered` in all three forms; each application's log has `the phone answered the page` |
| Phone: Self test panel › **Start the self test**, App Manager open on its list | The car shows "Preparing the test applications..." within a second (`self test: started for a phone`); with App Manager closed the phone says to open it |
| The guest's end | `guest.crash` `report <n> written`; its host logs `application exited (status 125, ...)`; no crash report of the test applications on the phone's list; no new core file |
| Results | `native`, `guest` and `module` all `start pass`, `screen` over 20 fps, `native.diag`, `phone` in all three forms (0.8.0: the module's and the guest's through the runner), `module.touch` (skips without touch) and every form's `cardata` pass with the ignition on (0.5.3: no car data in the guest and the module, their runner could not read it), `manager.audio` `media, level 0, 0 gaps, 0 grown` (or `interrupt`: the Native audio setting), `manager.plugin` `loaded` (anything else: the installer's coding check would warn wrongly on this car), `denied` `nothing undeclared` in all three forms |
| Native audio switched, the test again | The tone is heard on the other input, `manager.audio` names it; no restart of App Manager |
| Second run | Nothing installed again; the results of this run only |
| An application running | The menu says it is stopped first; Start: "Stopping <app>", then the test |

## 11c. Manager update from the phone

A kit newer than the installed one, its `.nbtr` sent from the phone's Library.

| Action | Expected |
| --- | --- |
| Install on Review update | A dialog "Updating NBT Manager", "NBT Manager <version> starts in a moment", its bar filling; turning, pushing, BACK, OPTION, a tap or a swipe change nothing; 3 s later iDrive's blank screen for a moment, then App Manager in the new version without choosing it again; the launcher log has `GUI closed for the manager update`, `phone update staged`, `slot <n> verified, release <seq> (trial)`; the GUI log `started after the manager update; shown at once` |
| A camera or warning during those seconds | The camera or warning shows; App Manager stays hidden until it is chosen again |
| BACK out before the 3 s | App Manager closes; the new version starts at the next opening |

## 11f. The gateway for engine data

The ignition on; the debug log on; open Gauges (CONNECTION page) or run the
self test.

| Action | Expected |
| --- | --- |
| Gauges, CONNECTION | DME values, or after a few seconds `diag: gateway found at <address>` in the log and then values |
| No gateway | The log's `diag: gateway 169.254.21.3:6801 did not answer (errno <n>); dwc0 is ...`, a `diag: <link> is ...` line per other link (the VLANs on a G-series car), the vehicle identification answers, each address tried, then `diag: no gateway among <n> addresses on <m> links`: share the Manager log |
| Found once | `diag: gateway found at <address> (<why> on <link>, tester 0x<tt>)`; the next start of Gauges logs `diagnostics through gateway <address>:6801, tester 0x<tt> (found earlier)` and has values at once |
| No gateway, MOST tunnel | After the search: `diag: no gateway; through the head unit's MOST tunnel ...`; DME values on Gauges; a unit the tunnel does not reach: `diag: the MOST tunnel refuses 22 to <unit> (31 <code>)` |
| ENET cable plugged in while on the tunnel | Within a minute the log's `diag: the gateway answers again; the MOST tunnel is left` |
| An application declaring `12:mhd-monitor` (bridge 1.24) sends `2C 88 01`, through the gateway and through the MOST tunnel | An MHD flex fuel tune: `6C 88` and 36 bytes, byte 17 MHD's ethanol %; a stock engine: `7F 2C` and a code; any other `2C 88` request: status 2 |

## 11f. Video decoding

The SDK's decoder (`nbt/app/video_decoder.hpp`) with the test package
`video-probe` (SDK `make video-probe-qnx`): ffmpeg's A/V sync test (a flash
and a beep together each second, 800x480 at 30 pictures a second), looped,
the pictures on the application's surface, the sound through the mixer.

| Action | Expected |
| --- | --- |
| Start video-probe | The sync test fills the panel within 2 s, beeping each second; the log has `video: decoding 800x480@30 to surface 1291` and `audio: through the mixer` |
| Watch the flash and listen | Flash and beep together; note an offset (which comes first, roughly how much) |
| Watch 30 s | Smooth; every 5 s `decoder: ... taken, 25 skipped, 0 not in time` (the 25 before the first IDR picture), send time well under 33 ms |
| CarPlay phone connected meanwhile (a CarPlay car) | CarPlay unaffected when shown again; the probe still plays when brought back |
| Stop it | Back to iDrive; `video: closed after ...` |

## 11e. Touch screen

Confirm the manager's own tap, drag, swipe and return to iDrive on a physical
head unit before releasing bridge 1.10. Enable the debug log for this check.

| Action | Expected |
| --- | --- |
| Start an application with `touch` (the self test's module, Diagnostics); tap, drag | `touch: taken for the shown application` within a second of `handing the panel to ...`; the application follows the finger, iDrive makes no sound under it |
| Open App Manager | `touch: taken while the manager is shown` |
| Tap an application, Settings, a setting | As turning to it and pushing; `touch: tap, item <n>`; the row under the finger, not the one above or below (note the offset if any, and the make: MINI's round display) |
| Drag up and down a long list | The focus moves a row per row of travel |
| Swipe to the right | BACK; from the menu, App Manager closes |
| Start an application without `touch` (Snes9x, Doom); tap the middle and the upper left corner, drag to the left | `touch: kept from iDrive`; nothing happens: no sound, the application stays on the panel, and iDrive's screen is the same afterwards |
| A car with BMW Gesture Control: the volume circle over an application without touch, then over App Manager after a tap | The volume changes in both; `touch: hand gestures go on to iDrive`; a finger still does nothing over the application and works in App Manager |
| Close App Manager, MENU, MENU over an application without touch | `touch: back with iDrive`; iDrive's own screens react to touches again at once |
| Open Gauges, Diagnostics and the LVGL example on a touch unit | Swipe between gauge pages, tap a diagnostic row and cancel its clear confirmation, drag the dial and tap Reset. Check each target near both edges on the actual panel. |
| Leave a finger down and switch back to iDrive, then reopen the app | iDrive accepts touches immediately. Reopening the app performs no tap until a fresh press. |
| Nothing logged at the first touch | The datagrams do not reach the manager: note it with `pidin arg` and the system log |

## 11f. Microphone and voice prompts

Bridge 1.16. Debug log on; Android Auto with `mic` (a phone connected).

| Action | Expected |
| --- | --- |
| Start a voice request in Android Auto (Assistant), speak | `host ...: microphone on (16000 Hz)`; the phone hears you; nothing else records |
| Switch to iDrive mid-request | `microphone off (not on screen; ...)` within a second; back to Android Auto: on again |
| A navigation prompt while music plays | The prompt on the navigation channel (as iDrive's own navigation, its volume knob), music lowered under it and back after |
| A prompt with iDrive's navigation speaking | `prompt <n> on the navigation prompter`, or `... does not open: in the mix`; never both cut |
| Nothing recorded (`no microphone (the mixer does not record)`) | Note `pidin arg`, the system log and whether iDrive's phone call microphone works |

## 11g. Panel composed by the manager

Bridge 1.17. Debug log on; Android Auto with `panel` (a phone connected).

| Action | Expected |
| --- | --- |
| Android Auto comes on screen | `host ...: panel shown (<n> ms)`; the picture with no iDrive flash; the volume pill over it on a volume change |
| Swipe down from the top edge (favourites preview) | `panel shown under iDrive's favourites bar`; the bar over Android Auto, live |
| MENU, a camera view, reverse | `panel hidden`; iDrive's screen at once, never a black panel |
| Open App Manager from the phone with Android Auto shown | Android Auto steps aside first; nothing composed while the manager's window is up (`the manager's window has the screen`) |
| Stop Android Auto from the phone while shown | `panel back with iDrive` before it stops |
| `panel not shown yet: LayerManager did not take the order` | Note `LayerManagerControl get layer 0x80000000` and the log |

## 11d. Media sound without iDrive's screen

Native audio on `media`; iDrive restarted since the update (the shim loads
with iDrive); the debug log on.

| Action | Expected |
| --- | --- |
| Lock the car for a few minutes right after a start, so that the head unit sleeps within a minute of waking; start again; open App Manager; share the Manager log | `launcher ... capture: iDrive runs with the shim; kept for its next starts` some 15 s after the plugin's first line in each start, also after wake-ups of a few seconds; `capture: controller keys kept from iDrive`; the self test's `input capture` says `loaded` |
| An application with sound in a start without the shim (`no shim in iDrive`) | It stays on screen: `native audio: no capture shim in this start of iDrive ... the interrupt input instead` |
| Start an application with sound | It stays on the panel; sound as before, the volume down to 0; the plugin logs `capture diag kind=8 (audio connection hidden) fblock=0x03 fkt=0x0c03`; iDrive's entertainment source and its last-source memory unchanged (after the application, the radio is still the source) |
| The self test | Every form starts and reports; no fall back to iDrive |
| Switch Native audio to `interrupt`, start the application again | `audio mixer: ended for another audio connection (default)` in the application host's log; sound through the browser source (volume not below 25); no restart of App Manager needed |
| Back to `media` with another application's service playing | `audio mixer: still in use; ...`; the change applies once it stopped |
| A phone call or a navigation prompt while the application plays | iDrive shows and plays it as usual |
| The radio playing, then start the application | The application's sound replaces the radio and stays; iDrive does not bring the radio back while it plays (if it does: `capture diag` lines and the system log, the shim then has to keep the radio's row for iDrive); after the application, note what plays |

## 11g. Phone pages

The phone paired; each application's page under Car › the application ›
Phone page, opened while the application runs (bridge 1.11, manager 0.8.0).

| Action | Expected |
| --- | --- |
| Gauges on the car, its page open | The values of the page shown on the car, refreshed every 2 s; "Page on the car" changes the iDrive screen's page; Reset peaks clears the tops |
| Android Auto running, its page open | The connection as the menu says it, Wi-Fi network, USB, the NBT-AAD version; Restart Android Auto: "Restarting", the phone's Android Auto reconnects within a minute, the menu entry never shows Stopped (`phone: restarting Android Auto`, `restart: daemon answers` in its log) |
| An emulator (snes9x, PicoDrive: modules; FBNeo, PCSX: guests), its page open on the game list | The games, 50 at a time, "1–50 of N", Next and Previous change the rows within a second; a tap starts that game on the car |
| A game playing | Pause shows the car's pause menu, Resume closes it; Slot then Save state and Load state (the notice on the page and the car); Reset; Close game brings the car back to the list |
| An application without a page, or one not running | "This application has no phone page." / "The application is not running: start it in the car." |

## 12. Tools

Settings > Maintenance > Tools, after Status. Record `mount`, `pidin arg` and `ls -lR
/var/opt/nbt-manager` before and after.

| Action | Expected |
| --- | --- |
| Tools, Restart head unit | The question says the whole system restarts; BACK or Later returns to Tools on that entry; Restart head unit shows a dialog "Restarting the head unit" that takes no input (holding BACK 5 s closes App Manager), the head unit restarts, the debug log notes `restarting the head unit (OnOffDSICommander appreset)`, and the manager opens again with iDrive |
| Tools, Enable SSH, No | Back on Tools, on Enable SSH; nothing started |
| Tools, Enable SSH, Enable SSH | "SSH enabled" over "On until the head unit restarts"; the debug log notes `ssh enabled (OPT_DEBUG runs) until the head unit restarts` |
| SSH and telnet to the head unit as root | `pidin arg` lists `/bin/inetd /etc/inetd.conf`, `sshd -i` and `/bin/qconn`; `mount` still shows `/fs/sda0` read-only; no file under `/var/opt/nbt-manager` changed |
| Restart the head unit | `pidin arg` has no `sshd`; Tools, Enable SSH enables it again |

## 12b. Coding for apps (installer)

**Code for apps and Restore coding are off** (installer `coding::WRITES`): on a
Supra the values were off after the restart and the coding faulty
(head-unit-interfaces.md, "Coding for apps"). Only the Connect rows run now;
the write rows are the proof needed before turning writes on again, on a bench
unit or a car whose owner has BimmerCode's backup and recovery at hand. A
write passes only if, after the restart, the values are still `aktiv` and
BimmerCode or E-Sys reads the coding as sound.

The installer's coding tools (installer README, "Coding for apps"); debug log
on in the installer. Before writing on a coded BMW, set `A4A_REMOTE_APPS` to
`nicht_aktiv` with BimmerCode or E-Sys and restart, so App Manager is gone.

| Action | Expected |
| --- | --- |
| Connect, coded car | The details show `Coding read:` with three `setc …=AKTIV` lines and `Coded for apps`; the window says "coded for apps"; no Code for apps button. Anything else: record the raw `Coding read` line |
| Connect, uncoded car (writes off) | "Not coded for apps" with the BimmerCode (expert mode) or E-Sys steps; no Code for apps or Restore coding button |
| Connect, a car Code for apps ran on | The note to check HU_NBT's coding with BimmerCode or E-Sys |
| Connect, one value `nicht_aktiv` | The log says which value is off; **Code for apps…** shown |
| Code for apps…, confirm | Four steps; the details hold the script and `#SET RESULT: SUCCESS`, `#LAST STORED CHANGE_ID=`; "Coded for apps"; the restart question |
| Restart, Connect | Coded; App Manager in iDrive; **Restore coding…** shown |
| Ignition off, car asleep, on again, Connect | Still coded |
| Restore coding…, confirm, restart | The value is `nicht_aktiv` again, App Manager gone, no Restore button; `/var/opt/nbt-manager-coding` gone |
| SSH on `hu-jacinto` (two-CPU units) | Connect reads the coding (through `on -f hu-omap`), or record the `Coding read` line |

## 13. Toyota GR Supra

The Supra (A90, J29) carries the same NBT EVO ID6 unit with Toyota's HMI. Nothing
here has run on one yet; a Supra owner's first run covers sections 1 to 6 and 11b,
then these rows. NBT-AAD's notes are the reference for what differs.

| Check | Expected, or what to record |
| --- | --- |
| Installer, Connect and Enable SSH | The gateway answers discovery; SSH opens, or activation enables it |
| Panel size | The debug log's panel size (NBT-AAD's Toyota default is 1280x480, the SDK's desktop size): the menu fills it, drawn at the panel's own size (`the menu drawn at 1440x540` or `1280x480`, density 2), apps report the same size |
| Coding | Connect reads `NICHT_AKTIV` three times and gives the BimmerCode or E-Sys steps (Code for apps is off: section 12b); after coding with BimmerCode and a restart, App Manager appears |
| iDrive entry | App Manager in the Toyota menu. NBT-AAD reports one firmware (NBTevo_T22181I, Middle East) whose HmiMain3D never loads a plugin: record the firmware |
| Controller and buttons | Which hard keys reach the manager; MENU closes it, BACK goes back |
| Phone opens the manager | App Manager closed, car stopped, an install from the phone with iDrive on home, navigation, media and the welcome screen in turn: the manager shows each time with no key press (`the manager shown over iDrive's screen <n>`), BACK returns to that screen (from the welcome screen: iDrive's menu, after `MENU ... handed to it` and `key for iDrive` pressed and released; Bluetooth connects while the manager is open); over Android Auto (ours): closing returns to it (`asked to come back`); an application started from the list on screen: the manager comes in front (`iDrive signal front`), closing returns to the application; reverse with the manager open: aside at once; a second try right after a refused one is tried anew; Top View: `phone wake busy`, iDrive untouched |
| Camera views | Top View (context 692 in NBT-AAD) and reverse take the screen over an app, and the app comes back after |
| Reverse, then a call, over Gauges or an emulator (started from the list) | Each takes the screen; the application comes back by itself, continued, about 1 s after it passed (plugin: `<app> comes back: ...`) |
| NAV or MENU over Gauges | iDrive's screen stays; BACK to the manager's blank state brings Gauges back |
| Self test | Every row passes or skips with a reason; the report shared from the phone |
| Theme | Automatic shows the Supra theme (orange-red glow line): the log's `theme auto, car supra`. `car unknown`: record whether `/var/opt/conn/carplay/carplay.ini` exists |
| Android Auto | Car make `auto` resolves to Toyota from `carplay.ini`; Cluster `j29` shows turns |
| Accessory (bridge 1.19) | Debug log on, Android Auto over USB: `accessory: claimed /opt/mm/bin/devc-serusb-aoap` (or `stopping devc-serusb-aoap`), `switched to accessory mode`, `open as link 0`; the phone starts Android Auto over the cable; unplugging ends the session, replugging starts a new one |
| Wi-Fi (bridge 1.21) | Debug log on, Android Auto wireless: `Wi-Fi hotspot: up on uap0, name known, 1 passphrase(s)` or `Wi-Fi Direct: up on wfd0, name known, 1 passphrase(s)`; the phone joins as before |
| SPP (bridge 1.21) | Debug log on, Android Auto wireless start: `SPP link <n> opened for the application`, no `not handed over` line (descriptor passing on QNX 6.5); the phone gets the Wi-Fi credentials over Bluetooth |
| Capture (bridge 1.22) | Debug log on, Android Auto with the favourites strip on: touch a favourite button; `iDrive's favourites bar copied (64 of 540 rows)` (or the panel's numbers) once, no `no copy` or `bar not shown` line; the labels show over Android Auto while the finger is on the buttons and go with it |
| Tap (bridge 1.21) | Debug log on, Android Auto in native audio with the gesture camera and a J29 cluster: no `tap ... off` line; gestures act as before; the track title shows in the cluster's list; few or no `copies dropped`, no `frames over` |
| DSI (bridge 1.19) | Debug log on, Android Auto: `dsi: BSS_GAP.SGBluetoothGap 35.0 started`, no `refused` line; the phone starts Android Auto wirelessly as before |
| SOME/IP (bridge 1.18) | Debug log on, Android Auto navigating: `someip link <n> to kombi open`, turns on the cluster as before; no `refused` line; after stopping Android Auto the cluster's arrow clears |
| Gauges and Diagnostics | The B58's readings and the fault-code units answer through the gateway |
| Screens kept (692, 1013, 1023) | Phone open refused while a camera view or a Bluetooth pairing's phone-name screen shows; the manager's window is not hidden by either when already up |
| Head unit (bridge 1.20) | Self test: `unit.firmware` names the build, `unit.wifi` the Wi-Fi parts, `native.headunit` an answer size (its `head unit F101` lines in the self test's log); the debug log's `head unit:` lines at the worker's start |

## Android USB phone candidate

Follow [USB phone access](usb-phone-access.md) and its hardware matrix before
release. Test without head-unit Wi-Fi or phone Wi-Fi, with USB debugging off.
Verify car-side Yes/No without digits, unlock guidance, saved USB mode, per-car
method selection, large transfers/cancellation and approved-work recovery after
detach. Release USB and unplug/replug before testing wired Android Auto; verify
both ownership directions and OEM driver restoration. Host/VM checks are separate
from these physical acceptance checks.

- Open Manager without opening a pairing menu: an existing phone can use both
  Wi-Fi and USB. With no Wi-Fi hardware, cable access still works. Release USB
  frees wired Android Auto; reopening Manager restores USB when ownership allows.
- Switch a saved phone-app car between USB and Wi-Fi, then back: same key, name,
  history and cached apps; wrong car, missing cable and cancellation retain the
  previous choice. A Wi-Fi failure shows the availability/USB hint.
- Android Auto Connection=auto starts on USB with zero Manager Wi-Fi pairings,
  and Wi-Fi Direct with one; explicit choices survive pairing changes. Check after
  restarting Android Auto so its launch snapshot is refreshed.

## Shared HUD (bridge 1.25)

With the vehicle parked, select only the matching renderer profile. Confirm
no output while off, during a health check, or in Gauges demo mode. Verify
RPM and gear against the cluster, including P, R and N. Check turns,
distance updates and UTF-8 road names on compatible profiles. On 6WB check
how far RPM and gear lag the cluster, then test a static navigation image and check both orientation and clear. Start
factory guidance before and during a request, then try a direct cluster
writer. Verify no competing output or cancellation of the incoming route.
Pause, disable, stop and kill the client. Check that the last item expires.
Disconnect the display and stop the renderer. Check that Manager and the
app remain responsive. Record the firmware, layout and observed latency.

### Picture and stream tests

Use the standard NBT Evo worker and its matching plugin. On a fresh
installation verify HUD / KOMBI starts Off before selecting a profile.
Record the selected display and verify the actual picture as well as replies.

| Test | Expected result |
| --- | --- |
| Shared HUD PiP on NBT Evo (1.25), stationary bench | Select G30 or J29. Check that the matching plugin reports Park, the dedicated address is available and the car selects a known sink. Show a map, a drawing and a full-colour frame. Check the edges and verify that the other display shows no spurious turn. Send a turn, then let it expire. Check that a fresh map returns. Verify that navigation takeover leaves the successor intact and normal stop removes the image. |
| Simulated driving, HUD and navigation | On the bench, switch from Park to a forward gear, increase speed, shift gears, stop in Drive and return to Park. Check that the stream remains available and frames keep changing. Start a new stream in Drive. Repeat on each G30 destination, J29 cluster and 6WB. |
| Simulated takeover in Drive | Activate reverse, PDC and native guidance separately. Confirm PiP yields without blanking the successor. Restore idle guidance and fresh forward gear data and send a new map. Let one sample expire and verify streaming stops. |
| Supra J29 PiP, stationary bench | With HUD navigation enabled, confirm that both auto-fit and 460 × 237 frames appear only in the cluster. Verify that a 277 × 160 video request leaves a native turn intact. Stop and restart the cluster stream. |
| Reverse camera or PDC during PiP | The new owner keeps the display. After the camera closes and the car is parked, check that a fresh request can show a picture, then RPM and gear. Repeat twice. |
| CarPlay and factory guidance, tested separately | Start guidance over the picture, then end it. Check the actual panel for fresh RPM and gear after iDrive reports idle. Repeat with a new picture. Record any delay or blank panel even if all messages were acknowledged. |
| Destination changes during setup or a post | Change the offered sink after state 1, then during streaming. Check that the old session sends no further guidance or blank. |
| Missed or late reply to state 7 | Interrupt the renderer and restart it. Confirm the same sink and controller before the complete end is repeated. Verify visible RPM and gear on the next request. Repeat with a different sink or active navigation and confirm no cancellation. |
| Clear, Stop, application crash and display process restart | Check expiry, removal of the last picture and successful reacquisition. Check that the next route is never cleared. |
