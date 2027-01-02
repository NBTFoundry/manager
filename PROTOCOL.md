<!-- SPDX-License-Identifier: MPL-2.0 -->
# Local control and application contract

The worker receives a connected private stream descriptor from the launcher, which starts it before the GUI and gives the GUI the other end (`--worker-fd 5`). The manager GUI must ensure that a local user action is the only source of approval; the GUI controller produces approval only from controller input (see docs/controller-input.md). HTTP clients have no access to this descriptor. Lines are ASCII and terminated by a newline; only the file names in `FILES` and `FILES USB` replies may also hold UTF-8 characters (docs/files-bridge.md). Responses are one line, with fields separated by tabs. A connection must first send `HELLO 1`; it receives `HELLO\t1`. Unknown protocol versions cannot issue commands. The GUI's client performs this handshake when it takes over the channel.

Commands in protocol 1:

| Command | Purpose |
| --- | --- |
| `LIST` | List provisioned application IDs: `APPS`, a count (at most 64: one more is refused when it is installed), then the names. A name followed by `\|update` is an application this manager does not run until it is updated ("Disabled until updated"). One application never costs the others their place: a profile that is not the manager's own private file (a folder, a link, writable by others) is left out, never loaded, and the debug log names it, as it says how many are beyond the 64 listed; `REMOVE` takes either by name. `ERR list` only when the profiles' folder itself cannot be read. |
| `SESSION <app> <interface> <port>` | Open a local install waiting session. Production uses `wfd0:8080`, coordinating MOST `0xA0.03` (`WLANState3` / `SelectWLANState3` / `WLANConfiguration`) and verifying `wfd0` link/IP readiness before replying (`ERR network-unavailable` on failure, leaving CarPlay `0xA0.01` / `uap0` untouched; the group stays on after `CANCEL`, expiry or exit, [docs/android-auto-wifi.md](docs/android-auto-wifi.md)); tests also permit `lo` and an ephemeral port. Reply: `SESSION\t<IPv4:port>`, then `\t<ssid>\t<passphrase>` when available. No HTTP credential is issued. Clear the response after use; show the passphrase only inside the Wi-Fi QR. |
| `SESSION <interface> <port>` | Generic waiting session: the verified package names the application. A paired phone can also upload while the manager is on its main menu. |
| `STATUS` | Return manager state, selected app, installed and proposed versions, proposed sequence, package digest and status text. A reviewed or installing package may add a ninth field (its developer key's name, `-` for the apps key), a tenth (`perm:<hex>:<hex>`, its permissions) and an eleventh (`run:<index>:<total>`, its place in a phone's update run, "Update runs", or in an update batch's installs; `batch:<count>` at a batch's review and `batch:<count>:<installed>` at its end, `recv:<received>:<count>` while its packages arrive, "Update batches"; the ninth and tenth are then always there). |
| `BATCH` | A phone's update batch ("Update batches"): `BATCH`, a count, then one `<app>\|<installed>\|<version>\|<added permissions>\|<developer key>\|<outcome>` field per package sent, in order; `-` for none, permissions in hex (`0` for none), the outcome `kept`, `installed`, `failed` or `left:<reason>` (left out after its check). |
| `PROGRESS` | The install step under way and its percentage: `PROGRESS\t<step>\t<percent>` ("Install progress"). |
| `AUTOSTART <app>` | Manager-owned boot preference and guard: `AUTOSTART\t<off|on>\t<ready|blocked>`. Missing records default to off/ready; malformed or unsafe records return `ERR settings`. |
| `AUTOSTART <app> <off|on>` | Persist the boot preference; replies `OK` or `ERR settings`. Toggling does not reset the guard. Separate from signed app settings and their keys. |
| `START <app>` | Explicitly re-arm the boot guard, then start a provisioned application in its own detached host; it keeps running after the worker and the GUI exit. Returns `ERR quarantined` if `state/<app>/fault-guard` has reached 3 faults (or is malformed/unreadable), `ERR incompatible` if this manager does not run it ("Disabled until updated"). A ready running app granted `show` receives a bring-to-front request; otherwise `ERR running` keeps the GUI open. `OK screen` when the app is granted `show` and its host has the application surface (the GUI hands it the panel), `ERR screen` when another app's host has that surface, else `OK`. |
| `STOP [<app>] [fault]` | Ask the application's host, and its service's (`docs/service-bridge.md`), to stop them (without an argument: the last selected application); replies `OK` before it has exited. Passing `fault` increments `state/<app>/fault-guard` under the application's transaction lock (used when the GUI aborts a hung or non-appearing surface). |
| `UNBLOCK <app>` | Clear `state/<app>/fault-guard` after three consecutive application faults; replies `OK` or `ERR unblock`. |
| `REMOVE <app>` | Uninstall a stopped application, as confirmed in the GUI: its profile (it leaves `LIST` at once), keys, executable, state and data, all within the managed root (`src/lifecycle/app_remover.cpp`, `src/storage/app_removal.cpp`). Replies `OK`; `ERR running` while its host, lease or lock shows it running; `ERR busy` during a session, an installation, a stop or a manager update; `ERR missing` when nothing of it is left; `ERR remove` when a removal fails part-way (run it again: it completes). Never `manager`. Links in its data are removed, never followed. |
| `RUNNING [status]` | List the provisioned applications whose host runs: `RUNNING`, a count, then the names. With `status`, each name may be followed by `\|<text>` for a valid ready/granted status label. Split only at the first pipe; text can contain pipes. Missing status leaves a plain name. Maximum response is 4096 bytes including newline and terminator. A name the GUI's last `LIST` lacks (installed since) is no protocol error: the GUI leaves it out and asks for `LIST` again, at most every 5 s while it stays unlisted. |
| `HIDDEN` | How many installed applications `LIST` leaves out, being more than the 64 it names: `HIDDEN`, a count. The GUI asks once after a `LIST` of 64 and tells the driver to uninstall one. |
| `SERVICES` | List the provisioned applications whose service runs (capability `service`, `docs/service-bridge.md`): `SERVICES`, a count, then the names. `RUNNING` lists applications only; the GUI shows a service running alone as "service running" on its row, where holding the push stops it. |
| `SETTINGS <app>` | The settings the application's installed package declares, with their current values: `SETTINGS`, a count (0-12), then one `key\|label\|value\|choice,choice` field each. `ERR settings` when the stored declaration is unreadable. The reserved name `manager` has the manager's own settings (below). |
| `SET <app> <key> <value>` | Choose one of a declared setting's values; startup-only applications read it when they next start; live-settings apps can re-read the snapshot. `ERR settings` for an undeclared key or a value that is not one of its choices. |
| `APPROVE <package-sha256> normal` | Approve the exact verified package: an application installs at any sequence, older or the same as the installed one too (the record's highwater keeps the highest); NBT Manager itself only goes forward. `recovery` in place of `normal` (managers before 0.20.2: an older release) is accepted and the same. Replies `OK installing` once accepted. |
| `CANCEL` | Close the session, abort an upload in progress and discard its staged upload. |
| `QUIT` | Stop the worker (status 0). The GUI never sends it: it closes its end of the channel, and the worker ends with status 0 too (`exit (control channel closed)` in the debug log). Any other end is a failure: status 1, the cause in the debug log (`exit (failed: <cause>, errno <n>), status 1`) and on standard error. |
| `SETUP` | Bring the stable launcher and the iDrive plugin to the active, confirmed manager release (see "The manager's own installation"). It runs on the worker's job: the reply comes when it ends, and later commands wait for it. `SETUP\tcurrent`, `SETUP\tlauncher`, `SETUP\tplugin` or `SETUP\tboth` (what was replaced); `SETUP\ttrial` while an update is on trial and `SETUP\tbusy` during an application update, a verification or a copy (ask again later); `ERR setup`, with the reason in the debug log. |
| `IDRIVE RESTART` | Restart iDrive (`OnOffDSICommander appreset`), which restarts this manager with it. Sent only when the driver chose Restart iDrive on the car. `OK` once started, `ERR restart`. |
| `SSH ENABLE` | Start the head unit's SSH, telnet and qconn as root until the next restart, as an SSH unlock does: `OPT_DEBUG` (package 0, which hosts `inetd` and `qconn`) is requested to run on the process manager. Nothing is written on any filesystem, and the package's configured state is stopped, so a restart closes them again. Sent only when the driver chose Enable SSH in Settings > Tools ([docs/system-tools.md](docs/system-tools.md)). `OK` once requested, `ERR ssh`. |
| `SELFTEST PREPARE` | Settings › Self test ([docs/self-test.md](docs/self-test.md)): on the worker's job, verify the running slot's release against the manager key and install, or keep, each bundled application it carries (ids `manager-...`, hidden from `LIST`); clear their fault guards and last reports. `SELFTEST\tready\t<app>,<app>,...` when it ends (no names: none to run), `ERR busy` during a session, an installation or a manager update. |
| `SELFTEST REPORT <saw> <heard>` | After the GUI ran them (`y`, `n` or `-` for the colour bars and the beeps): the worker's checks, each application's `data/<app>/selftest.txt` and the answers, kept in `state/manager/selftest.txt`. `SELFTEST\t<passed>\t<failed>\t<skipped>`, then `\t<group>.<check>\|<f\|s>\|<detail>` for at most 16 that did not pass, failures first; `ERR selftest` without a `PREPARE` before. |
| `SELFTEST LAST` | The kept report's reply, `SELFTEST\tnone` without one. |

Private phone commands (after `HELLO 1`):

| Command | Reply / effect |
| --- | --- |
| `PHONE OPEN` | `OK`; pairing permitted for 60 seconds. Only Pair a phone emits this. |
| `PHONE CLOSE` | `OK`; close pairing and reject any pending pairing, removal or key change. `CANCEL` also does this. |
| `PHONE STATUS` | `PHONE\tnone`, `PHONE\t<pair\|remove>\t<action-id>\t<phone-name>\t<digits\|app>`, or for a developer key `PHONE\t<key\|unkey>\t<action-id>\t<phone-name>\t<key-name>\t<fingerprint>` (add or remove; the fingerprint is the key id's first 16 digits as `abcd ef01 2345 6789`). Every reply ends with `\tlink=<usb\|wifi\|none>`, drawn at the title row's right end: `usb` while a phone app's USB link is up (its heartbeat), else `wifi` for 5 minutes after a phone's last signed request over Wi-Fi (as long as the phone app keeps the car's network without one; the car cannot see a phone leave its Wi-Fi), else `none`. The door's last one is kept in `/dev/shmem/nbt-manager.phone-heard` for the manager's opening. |
| `PHONE YES <action-id>` | Confirm the immutable pending action; `OK paired`, `OK removed`, `OK key-added`, `OK key-removed`, or error. |
| `PHONE NO <action-id>` | Reject that action; `OK cancelled`, or error. |
| `PHONE LIST` | `PHONES\t<count>`, then `\t<key-id>\|<name>` for each (0-4). |
| `PHONE FORGET <key-id>` | Remove the phone's trust record; its next signed request fails. |

Action IDs are fresh random 16-byte lowercase hex strings. They expire with the
pending action and are never exposed over HTTP. A stale confirmation cannot
approve a replacement request from the same phone.

`STATUS` replies with `STATUS`, then tab-separated state, application, installed
version, proposed version, proposed sequence, package SHA-256 and message, then,
only when a developer key signed the proposed package, that key's name, then, only when
it declares permissions, `perm:<hex>:<hex>`: its permissions and those an update adds
(`include/nbt/permissions.h`, `docs/permissions.md`; the key's name is then `-` for the
apps key). Absent text is `-`;
the absent sequence is `0`. States are `0` idle, `1`
waiting, `2` verified, `3` installing, `4` installed, `5` failed and `7` receiving
(a phone's upload under way, "Install progress"). Proposed
version, sequence and digest exist only in states 2 and 3. Sessions are local
transaction deadlines (ten minutes), and carry no bearer credential.

The signed HTTP listener remains available for the worker's lifetime. Closing
the GUI closes that worker and listener. The independent door remains available
on 8081. The phone follows a result on the worker for five minutes after its
request; polling extends that period while installation is running.

In a generic session the upload is staged in `state/manager/session.upload`. When it is complete, the worker reads the application id from the manifest (without trusting it yet; never `manager`). For an installed application (it has a profile) it selects and recovers it as for an application-bound session, moves the upload to that application's staging path and verifies it against the key that signed the application's first package (the profile's signer, see "Developer keys") and the application's profile. For an application not installed here, it finds the trusted key that signed the staged upload (the apps key bundled with the manager first, then the developer keys), verifies it against that key and the package's own compatibility id and keeps it staged: `STATUS` reports the application with installed version `-`, and the GUI reviews it as a new application. `APPROVE` answers `OK installing` and then installs it from the staged upload on the worker's job (state `3`; `nbt_app_install_new`: executable, record, settings declaration, then the profile with the package's compatibility id and, for a developer key, `signer=<key id>`), removing first anything an interrupted install or uninstall left of it; the outcome is state `4` "Application installed" or `5`. There is no health check for a first install: nothing older exists to restore. Otherwise the session fails with `Package rejected: not an NBT Manager package`, `Package rejected: not an application package`, a verification reason or the selection's reason, and the staging file is removed. A package never selects a destination or a key. A generic session starts with no application selected.

`APPROVE` is meaningful only after a session has verified a package, and is bound to that package's SHA-256. A client must not expose this command to HTTP. The worker recovers an application before selecting it for a session or starting it; startup does not currently scan and recover all provisioned applications.

Running applications outlive the worker. `START` launches the worker binary as `--host <app>`, detached from the worker (double fork, own session). The host takes an exclusive lock on `state/<app>/host.lock` for its lifetime (a second host for the same application exits with status 3), recovers an interrupted transaction under the application's transaction lock, starts the application with the contract below and watches its heartbeats. It ends when the application exits or breaks the contract; on `SIGTERM` it first stops the application (`SIGTERM`, then `SIGKILL` after five seconds), reading its output meanwhile so that what it writes as it ends reaches its log. "Running" means the host lock is held, and the worker signals only the pid the kernel reports as its holder. If a host is killed, its application sees the heartbeat pipe close and exits.

A command whose handler fails (a reply that does not fit, a value it cannot format) is answered `ERR internal`, logged, and the worker serves the next one. Only the channel itself ends the worker: a reply that cannot be written, input that is no command.

Commands do not wait for an application to exit, so the control channel stays responsive. `STOP` sends `SIGTERM` to the host; the worker's loop sends `SIGKILL` to a host still running after eight seconds and reports failure after fifteen. `STATUS` reports `Stopping application` and then `Application stopped`. Installing over a running application stops its host first, checks the candidate's health as the worker's own child, then starts a new host for it; a failed candidate is restored and the previous version restarted in a host. After `OK installing`, the state is `3` (installing) while the worker stops a running application, installs the package, starts the candidate and checks its health. A failed candidate start or health check also stays in state `3` while the previous executable is restored. The outcome is state `4` or `5` with a message. `APPROVE` returns `ERR install` only when it is not accepted: wrong digest, no verified package, an expired session, or while the worker is still stopping an application that failed its lifecycle contract. Approval during a requested `STOP` is accepted, and the application stays stopped after installation. `START`, `STOP` and new sessions are refused while an installation is in progress. Worker shutdown still stops a child synchronously.

## The manager's own installation

First setup writes the stable launcher (`manager/nbt-manager-launcher`) and the
iDrive plugin (`Plugins/NbtManager`) once; a manager update stages only the GUI
and worker in a slot. As soon as its list is read, the GUI sends `SETUP` before
any other request (the menu busy until it answers), and again every 1.5 s while
the update is on trial (`SETUP\ttrial`) and as its check ends, its list showing the check in a modal
with its progress over the launcher's 5 s health check, the menu taking no
key meanwhile; the restart question, or "NBT Manager <version> is ready" (a
dialog), follows in the same sitting. The worker compares both, file by file by
SHA-256, with the active release, verified against the installed manager key.
When all match (an update that changed only the GUI and worker; the build is
reproducible, so an unchanged plugin keeps its checksums) nothing is written or
remounted and no restart is asked. Otherwise it replaces what differs:
the launcher through `manager/nbt-manager-launcher.next`, checked and renamed
over it (a running launcher keeps its file); the plugin by remounting `/fs/sda0`
read-write (`mount -uw`), writing and checking the new set in
`Plugins/.NbtManager.setup`, renaming `NbtManager` to `.NbtManager.old` and the
setup folder to `NbtManager`, removing the old folder, and remounting read-only
(`mount -ur`, also after a failure). No file iDrive has loaded is rewritten. A
swap interrupted between the renames leaves no plugin until the next `SETUP`
completes it. When the plugin was replaced the GUI asks "Restart head unit?" with
Later focused; only Restart head unit sends `SETUP NAMES`, then `IDRIVE RESTART`
("App shortcut").

## Manager updates from a phone

A paired phone uploads a manager release (`NBTRLS1` to `NBTRLS4`) like a package. In the
session the worker verifies it against `trust/manager.pem` and the profile's
compatibility, and refuses it (`Package rejected: <reason>`) when it is not
newer than the high-water mark, while another update is pending, or while the
stable launcher is not the active release's (`update NBT Manager once with the
installer first`: an older launcher cannot stage it; the same answer when the
stable launcher does not list the release's format in `--capabilities`). `STATUS` then reports
application `manager` with the running and the new version; the GUI reviews it
as "NBT Manager". `APPROVE` re-verifies it
under the operation lock, moves it to `state/manager/release.upload`, writes
`state/manager/stage.request` (`NBTSTAGE1\nsha256=<hex>\n`) and reports state
`4` "NBT Manager <version> starts in a moment". The worker
does not stage it: the launcher holds the staging locks while the manager runs.
The GUI shows the result until the phone has read it in `/v1/status` (it asks
once a second; the worker then sets `/dev/shmem/nbt-manager.update-told`), for
1 s at least and 3 s at most, then ends with status 3; the launcher removes
the request, stages the upload as `--stage-update` would, except that it moves
the file into the slot instead of copying it, and runs it on trial
at once (a GUI that ends otherwise leaves the request for the next opening,
which does the same); once confirmed, `SETUP` brings the launcher and the
plugin to it.

iDrive stays held on the manager meanwhile, with the plugin unchanged: it
counts the manager as running while `gui.lock` is locked and the liveness line
is fresh (`plugin/launcher_spawn.cpp`). The GUI locks byte 0 of `gui.lock`;
the launcher locks byte 1 once a GUI not on trial is ready (none with a GUI
before 0.5.2, which locks the whole file). The ending GUI writes the liveness
line with the launcher's pid, and the launcher rewrites it every 250 ms until
it starts the new GUI with `NBT_MANAGER_HANDOVER=1`; that GUI writes its own
line first thing and, when the plugin's last signal was "show", shows itself
at once. When the launcher could not keep both (byte 1 not held, a gap over
1 s in the line), it removes the line and waits 1 s: the plugin releases
iDrive, and the new GUI shows when the driver opens App Manager.

A shown menu that lost its worker ends the same way, with status 1: the line goes to the
launcher, which restarts both (after 0.5 s or more) with `NBT_MANAGER_HANDOVER=2`, and
the new menu shows itself at once. Up to 0.60.3 iDrive was let go and the new menu stayed
hidden. Once the restart budget is used up the launcher lets iDrive go.

`GET /v1/manager` (worker and door) answers
`MANAGER\t<version>\t<sequence>\t<formats>[\t<platform>]\n`: the active release's version and
sequence, and the formats an upload can use now: `NBTRLS1` and those the stable
launcher lists, then the package formats the worker installs and the patches it applies
(`NBTRLS1,NBTRLS2,NBTRLS3,NBTRLS4,NBTMGR1,NBTMGR2,NBTDLT1`); 503 when the installed
release cannot be verified. `<platform>`, the `platform=` of the unit's releases and
packages, comes only from a unit other than NBT EVO (`qnx6.5-x86`, the NBT):
NBT EVO keeps the four fields, which released phones require; none means
`qnx6.5-armv7le`. A manager without the route (404, or `400` before
routes were added) reads releases only up to `NBTRLS2`; one without `NBTMGR`
in its list installs only `NBTMGR1` packages. The phone checks the list before
an upload and asks for an NBT Manager update first ("Compressed packages").

## Bringing a running application to the front

A package opts in with `bridge=1.0` and `show` in `bridge-uses` or
`bridge-optional`. The application installs a `SIGUSR1` handler **before its first
readiness heartbeat** and restores its own window from the main loop when
requested. The handler should only set a `volatile sig_atomic_t` flag; rendering
and allocation stay outside signal handlers. Repeated requests may coalesce.
The launch grant `NBT_BRIDGE_CAPS` determines which capabilities the instance
actually has; an undeclared capability is never granted.

The host holds a lifetime write lock on byte 0 of `state/<app>/host.lock`.
After its child is ready, a host granted `show` additionally takes a read lock on
byte 1. The worker checks that both locks belong to the same kernel-reported
PID before sending that host `SIGUSR1`. The host forwards only to its own
unreaped child and only with the grant; it withdraws the marker before stopping
the child and does not forward while stopping.
Locks disappear on exit, so no persisted PID/capability file can become stale.
A whole-file writer is not a show marker.

`START <app>` replies `OK` once a start or show request is accepted. Display
success is asynchronous and needs hardware validation.

**The application surface.** A user host granted `show` takes a write lock
on byte 0 of `state/manager/surface.lock` before it starts the application
and passes `NBT_SURFACE=1291`, the one LayerManager surface for applications
(`docs/head-unit-interfaces.md`); the lock goes with the host. A second
application granted `show` is refused while it is held: `START` replies
`ERR screen` and starts nothing (a host that still loses the race starts its
application without `NBT_SURFACE`). For an application granted `show`,
`START` replies `OK screen` when it starts one, and when it forwards a show
to a host holding the surface. The GUI then hands that surface the panel
while the plugin keeps iDrive held (`docs/controller-input.md`). When the
application ends (`RUNNING` no longer lists it after it was seen running; its
surface can stay on the layer, drawn by nobody), leaves the panel or never
appears within 10 s, the manager takes the panel back and shows its list;
after a plain `OK` it stays open, and closes once an application that holds
iDrive itself (`hold`, `panel`) begins its hold (`docs/app-bridge.md`,
"Chosen in the manager"). Health checks never get a surface. A running host without
the grant, or still awaiting readiness, gives `ERR running`; the GUI displays
"<app> is already running" and stays open. Transport/host lookup failures give
`ERR start`. `RUNNING`, `STOP` and the readiness/health contract are unchanged.
The host tests' application (`tests/fake_app.cpp`) restores its existing Screen window on a granted user show request;
health-check launches ignore show requests and keep the controller untouched.

**The panel surfaces.** A user host granted `hold` and `panel` (bridge 1.17)
and no application surface takes a write lock on byte 1 of the same file and
passes `NBT_PANEL=1282,1281,1283`; it composes those surfaces on layer
0x80000000 as the application's hold requests say (`docs/app-bridge.md`,
"Panel"), and puts surface 256 back before the application stops. A second
such host starts its application without `NBT_PANEL`.

**Paused while iDrive is shown.** When iDrive takes the screen from an
application the GUI showed (NAV, MENU, OPTION and the other hard keys, a
call, a warning), the GUI sends its host `SIGUSR2` and the host stops the
application's process group with `SIGSTOP`. Meanwhile the host discards MOST
messages and gamepad input for it (they are not queued for later) and does
not count its missing heartbeats. A show request (the user selects it in
App Manager: `START` replies `OK screen`) continues it with `SIGCONT` before
forwarding `SIGUSR1`; its heartbeats are due again within 3 s. After 2
minutes paused the host stops it as `STOP` does (`SIGTERM`, then `SIGCONT`
so the stopped application receives it). An application needs no code for
this, but should expect time to jump across a pause and its audio device to
underrun.

## Application status lines

A user host granted `status` creates a fresh private regular file
`/dev/shmem/nbt-bridge1-<app>.status` and passes it as descriptor 5 with
`NBT_STATUS_FD=5`. The descriptor is absent for undeclared capabilities and
candidate health checks, and when the file cannot be created safely (the host
logs `no status channel`). The app owns its descriptor and closes it on exit.
Likewise a user host granted `most` passes its MOST socket as descriptor 6 with
`NBT_MOST_FD=6` ([MOST bridge](docs/most-bridge.md)).
Write one whole `<sequence> <text>\n` at offset zero and truncate to its new
length, without rename or fsync (`nbt_bridge_status_format` and
`nbt_fs_status_write` are reusable helpers). Sequence is canonical unsigned
64-bit decimal; text is 1-24 printable ASCII bytes, including spaces and pipes.
A single write does not guarantee an atomic record; malformed/torn reads fall
back until the next refresh. Status is display-only and never proves health.

A ready host holds a read lock on byte 3 of `host.lock` while its child is
running and granted `status`; byte 2 stays free to prevent merging with the
byte-1 show marker. The worker checks the matching lifetime owner before and
after its bounded read. Missing, malformed, symlinked, multiply linked,
non-private and special files are ignored. The marker is withdrawn before
child shutdown, and new hosts reset the old status bytes before launching.
Host tests use a fixed root-local equivalent rather than `/dev/shmem`.

## Application bridge requirements

Packages can declare three ordered fields after `sha256`, before settings:

```text
bridge=1.5
bridge-uses=
bridge-optional=show
```

`bridge` names the required major and minimum minor. Required capabilities must
be implemented; optional capabilities are granted only when available. The
current bridge is **1.6 with `show,status,live-settings,most,gamepad,controller,files,hold,car-data,net`**, so the example grants `show`.
This manager runs bridge 1.5 and later only (`NBT_BRIDGE_OLDEST_MINOR`): an
application declaring an older minor is disabled until updated (below).
An application declaring `most` adds a fourth field, `bridge-most=<policy>`, the
MOST functions it may use ([MOST bridge](docs/most-bridge.md)). One declaring
`files` (bridge 1.5 or later) adds `bridge-files=<policy>` after it, the files it
accepts ([files bridge](docs/files-bridge.md)). Bridge 1.6 adds, in that order,
`bridge-cds=<names>` with `car-data` (the iDrive car data it reads) and
`bridge-net=<rules>` with `net` (the TCP ports it may receive on); `hold` has
no field ([the bridge contract](docs/app-bridge.md), components 5-7).
Without these fields an application gets no bridge. All three fields are
required together, with canonical version numbers and bounded, unique,
disjoint capability lists. See [the bridge contract](docs/app-bridge.md) for
syntax, limits and the roadmap.

The worker checks dependencies after verifying the package and before review;
`STATUS` and the phone page report incompatibility through their existing failure
messages. It rechecks before installation. Installed requirements are part of
`NBTSTATE2` and its recovery journal (`NBTJ2`), paired with the executable across
confirmation and rollback. A MOST policy makes them `NBTSTATE3`/`NBTJ3`, which add
`bridge-most=` (`old_`/`new_` prefixed in the journal) after `bridge-optional=`;
a files policy makes them `NBTSTATE4`/`NBTJ4`, which add `bridge-files=`; a
car-data or network policy makes them `NBTSTATE5`/`NBTJ5`, which add
`bridge-cds=` and `bridge-net=` last.
Each version is written exactly when needed and a record of another version is
rejected, so an older manager never misreads a policy. No-bridge apps keep the
existing record formats.
The host refuses incompatible starts; user launches and candidate health checks
receive `NBT_BRIDGE=<served major.minor>` and `NBT_BRIDGE_CAPS=<granted names>`.
Absent optional capabilities are omitted. Legacy apps get neither variable.

### Disabled until updated

An installed application whose declaration this manager does not meet (a major
it does not serve, a minor newer than it serves or older than the oldest it
runs, a required capability it does not implement) is disabled, never started,
so a manager update cannot leave behind an application that crashes
(`include/nbt/app_compat.h`). Nothing is stored: each check reads the installed
record, so updating the application, or going back to a manager that runs it,
enables it again. An application declaring no bridge still runs.
- `LIST` marks it `<app>|update`; the GUI's menu shows "<app>  (needs an update)".
- `START <app>` replies `ERR incompatible`; the GUI says "<app> needs an update
  for this manager"; the worker's log has the reason.
- `SETTINGS <app> live` adds `+update` (and grants neither `live` nor `+files`):
  its page still opens, so it can be uninstalled.
- Automatic starts skip it without counting a failure.
- A package with such a declaration is refused at installation, with the reason
  ("declares bridge 1.4; this manager runs 1.5 and later").

Manager staging does not refuse an update that drops an installed app's required
bridge version or capability: it stages it and names the first application it
disables (`Disabled until updated: <app>: <reason>` on standard error); explicit
recovery writes `Recovery warning: ...` the same way. Release lines cannot state
the oldest minor the worker runs, so staging cannot see that one; the launcher's
provisioning adds it to the active release's lines. New app provisioning or
updates wait until pending manager activation is confirmed or rolled back. This
is the manager's first installable release; initial setup installs the current
launcher and ordinary later updates replace GUI/worker.

## USB gamepad bridge

Bridge **1.3** adds gamepad. Declared optional, it keeps an application
compatible with managers that lack it (they omit it); this manager runs bridge
1.5 and later, so applications declare 1.5. User launches granted the
capability receive NBT_GAMEPAD_FD=7, a nonblocking Unix datagram input channel.
Health checks never receive that descriptor or open USB. The channel remains
available without a controller; its state is disconnected while it has no
foreground entitlement. The manager GUI optionally uses the same service.
Bridge **1.23** adds a second pad on the same descriptor (byte 1 numbers
the pad), for applications declaring 1.23 or later.
See [the gamepad contract](docs/gamepad-bridge.md) for framing, controller
support, ownership, and required car validation.

## iDrive controller bridge

Bridge **1.4** adds `controller`: the iDrive controller (knob turn, push,
tilt, MENU, BACK, OPTION, COM, MEDIA, NAV, MAP) and the centre console's
favourite keys 1-8, decoded by the manager. User launches granted it receive
NBT_CONTROLLER_FD=8, a Unix datagram socket carrying one 16-byte state per
change (`include/nbt/controller_wire.h`; reader `nbt::controller::Input`,
`src/sdk/controller_input.cpp`). States reach only an application with a
surface that is not paused or, from bridge 1.15, one declaring `hold` while
iDrive is held for it; going quiet sends a released, disconnected state
first. No signed policy is needed and no raw MOST is exposed. See
[the bridge contract](docs/app-bridge.md), section 4.

## Touch screen bridge

The user process of a touch-enabled app receives panel input over fd 12 on bridge 1.10. See [touch input](docs/app-bridge.md#touch-input) for grants and the datagram format.

## Microphone bridge

Bridge **1.16** adds `mic`: the car's microphone on fd 13 (`NBT_MIC_FD`), recorded by the mixer only while the application asked and is on screen. See [microphone](docs/app-bridge.md#microphone).

## Applications' files

Bridge **1.5** adds `files`: a folder of files the user brings to the car, on
the head unit's hard disk, bounded by the signed `bridge-files=` policy. User
launches granted it receive `NBT_FILES_DIR`, read only for the application.
Bridge 1.5 also puts the gamepad's family in byte 3 of its state, for
applications declaring 1.5 or later. See
[the files contract](docs/files-bridge.md) for the policy, storage and checks.

A paired phone uses `/v1/files/list`, `put`, `data` and `remove` (routes
below). The GUI's Settings > Files page uses these commands; replies are one
line, files are addressed by their index in the worker's own listing, so names
never cross the command line:

| Command | Reply |
| --- | --- |
| `FILES <app> first` or `next` | `FILES\t<count>\t<used>\t<quota>\t<free>\t<more>`, then `\t<name>\t<size>` for up to 12 files, the first page or the next one; a game folder is one entry, `<folder>/` with the size of its files ([docs/files-bridge.md](docs/files-bridge.md)) |
| `FILES DELETE <app> <i>` | `OK`: file `i` of the last page deleted (a game folder, `<folder>/`, with its files) |
| `FILES SCAN <app>` | `OK`: the USB sticks are scanned on the worker's job |
| `FILES USB <app> <offset>` | `USB\t<phase>\t<reason>\t<done>\t<total>\t<percent>\t<count>`, then `\t<name>\t<size>\t<0 or 1: stored>` for up to 12 files from `offset`; phase `idle`, `scanning`, `scanned`, `importing`, `imported` or `failed`, reason `-` or a word |
| `FILES IMPORT <app> all` or `<i>` | `OK`: every file found, or one, copied on the worker's job |

Refusals are `ERR <reason>`: `app`, `busy`, `unavailable`, `invalid-command`
or a files reason (`quota`, `space`, `count`, `size`, `type`, `name`,
`missing`). `SETTINGS <app> live` answers `live+files` or `restart+files` (and
`+autostart` or `+autostart-paused`, "Autostart") for
an application granted `files`, and `+version:<version>` with the installed
version its page shows.

## Package information

A package may carry information for people, shown before it is installed
(the phone app shows it with the package; the car shows none of it), in
signed manifest lines after its settings: first up to eight properties, then
up to twenty lines of text.

```
property=<label>|<value>
text=<line>
```

A label is 1-24 and a value 1-64 printable ASCII characters other than `|`,
neither starting nor ending with a space (`property=Upstream|1.9.117`). A
text line is 0-120 printable ASCII characters; an empty one separates
paragraphs. Nothing reads them as instructions: they select no path, grant
nothing and are not stored on the car. They count towards the manifest's 2048
bytes. Any other line, or a malformed or misplaced one, makes the manifest
invalid; workers older than this format reject packages that carry them.
`tools/package.py --property '<label>|<value>'` and `--text '<line>'`
(`--text=` for an empty line) add them (repeatable).

## Compressed packages

A package (`.nbt`) is a 24-byte header, the manifest, a 384-byte RSA-3072
signature over both, then the payload. The header: the magic, the manifest's
and the signature's lengths (big-endian 32-bit), the payload's length
(big-endian 64-bit).

- `NBTMGR1`: the payload is the executable.
- `NBTMGR2`: the payload is the executable as one zstd frame, window at most
  8 MiB, nothing after it. The manifest's `size` and `sha256` stay the
  executable's; `stored_size` and `stored_sha256` (the zstd bytes) follow them.
- Verification checks the signature, then `stored_sha256` before decompressing
  anything, then decodes only the head for the ARM ELF check. The install
  decodes the payload once, into the new executable, and checks `sha256`.
- `NBTMGR3` to `NBTMGR9` are refused with "this package needs a newer NBT
  Manager" (`/v1/upload`: "update NBT Manager first").
- `tools/package.py` compresses by default (`zstd -19`, the `zstd` program);
  `--compress none` writes `NBTMGR1`.
- Workers before this format refuse `NBTMGR2` as "not an NBT Manager
  package": the phone checks `/v1/manager` first.

Manager releases compress the same way (`NBTRLS4`, docs/manager-release.md).

## Assets

An `NBTMGR2` package may carry files besides its executable: data, levels,
sounds, a helper program. They come as a `.tar.zst` (a POSIX ustar archive in
one zstd frame) after the executable's frame, install in `apps/<app>/assets`,
replace the previous version's folder whole and go back with it when an update
fails. An application finds them in `NBT_ASSETS_DIR` (absent without assets)
and treats them as read only; what it writes belongs in `NBT_DATA_DIR`.

Manifest lines after `stored_sha256`, all three or none:

```
executable_stored=<the executable's zstd bytes; the archive's frame takes the rest of stored_size>
assets_size=<the archive's size once decompressed: 1 KiB to 256 MiB, whole 512-byte blocks>
assets_sha256=<the archive's SHA-256 once decompressed>
```

`stored_size` covers both frames, still at most 64 MiB. The archive, as the car
extracts it:

- Entries are regular files (`0`) and folders (`5`) only: no links, devices,
  pax or GNU headers. Magic `ustar\0`, version `00`, checksums right, no link
  name. At most 4096 entries and at least one file; zeros only after the end
  blocks, which are there.
- A path (`prefix/name`) is 1-8 names of 1-64 characters `A-Z a-z 0-9 . _ + -`
  joined by `/`, none starting with a dot, 160 characters in all. A file is
  never written twice or where a folder is, nor a folder where a file is.
- Files whose owner may execute them become 0700, others 0600; folders 0700.
  Owners, times and other bits are ignored.
- Verification checks `stored_sha256` (the archive's bytes as stored); the
  archive is read once, by the install, which extracts it as it decompresses
  and then checks `assets_sha256`. Anything wrong fails the install and
  changes nothing.
- An update extracts the new files in `apps/<app>/.assets-<tx>`, moves the
  installed folder to `state/<app>/tx-<tx>/old-assets` with the executable,
  then the new one in place: nothing of the previous version stays among the
  new files. Recovery puts the previous folder back; confirming the update
  removes it. The application's data and settings are elsewhere and stay. The
  installed record names the archive's digest (`assets=`, `NBTSTATE7`; earlier
  managers refuse the record).
- `tools/package.py --assets <folder>` (repeatable) archives every file under
  the folder: sorted, owner and time zero, mode 0755 or 0644, so the same files
  give the same archive. Workers before 0.20.1 refuse such packages ("invalid
  manifest"). Command line only: a package description (`@file`) cannot name
  a folder or another file of arguments.

## Patch updates

An update can be sent as a patch of the version installed in the car
(`.nbtd`, `NBTDLT1`), a few percent of the full file. The full files stay what they
are, and always work: a patch only saves the transfer. The phone sends one when
`/v1/manager` lists `NBTDLT1` and the car has the very version it was made from.

The file: a 16-byte header (the magic `NBTDLT1\n`, the manifest's and the
signature's lengths, big-endian 32-bit), the manifest, a signature by the key of what
it updates (the apps key, a developer key or the manager key), the payload. The
manifest, every line in this order:

```
app=<application, or manager>
version=<the version it gives>
base_size=<bytes of the installed file>
base_sha256=<its SHA-256>
size=<bytes of the file it gives>
sha256=<its SHA-256>
head_size=<bytes of the new package's own header, manifest and signature; 0 for manager>
segments_size=<bytes of the segments>
assets=<none, kept or full>
assets_tree=<with kept only: the digest of the installed asset files>
stored_size=<bytes of the payload>
stored_sha256=<its SHA-256>
```

- The file is an application's executable, or NBT Manager's whole `.nbtr`
  release (docs/manager-release.md), which comes out byte for byte.
- The payload: the new package's header, manifest and signature as they are in its
  full file; the segments; with `assets=full` the new package's asset frame.
- A segment gives the next 4 MiB of the file (the last one the rest): base offset,
  base length (at most 8 MiB) and frame length, big-endian 32-bit, then one zstd frame
  compressed against that range of the installed file (`zstd --patch-from`). A patch
  takes about 13 MB of memory.
- `assets=kept`: the asset files did not change and are not touched.
  `assets_tree` is the SHA-256 of every file's digest, sorted; a file's is the SHA-256 of
  `x` (executable) or `f`, its path, a zero byte and its bytes.
- `base_size=0`, for `manager` only: no installed file, the whole release
  compressed.

The car checks the signature, `stored_sha256`, the new package's own signature, then
the installed file (and asset files) against the patch, before it decompresses
anything. It then makes the whole file once without keeping it, so what the driver
reviews is known to install; the review, `APPROVE` and the transaction are those of the
full package. NBT Manager's release is written out and goes on as an uploaded one.

**When it cannot be used**, whatever the reason (another version installed, files
that changed, damage, too little memory or space), nothing shows on the car's screen
and nothing of it stays. The upload's reply or `/v1/status` says
`STATUS\tfull\tSend the full package`, and the phone sends the full file. In an
update run or batch the full file takes the patch's place; the patch does not count.
A patch for an application that is not installed is answered the same way.

`tools/patch_package.py` makes a patch of two full files; `nbt-apply-patch`
(`tools/apply_patch.cpp`) checks one with the car's code against both.

## Install progress

The car's install screen follows every step on one screen from the upload's
first byte: a bar for the whole install above, one for the current step below.

- `PROGRESS` replies `PROGRESS\t<step>\t<percent>`: `0` none, `1` Download
  (the upload's bytes), `2` Decompress (the executable written out of the
  package, by stored bytes), `3` Move (on the flash and in its place), `4` Test
  (the health check, by time). The GUI polls it with `STATUS` every 500 ms.
  An application's Move takes no time to speak of and has no step on the
  screen: it shows as the end of Decompress.
- While a phone's upload streams, `STATUS` reports state `7`, "Receiving the
  package", unless a package is verified or installing. Once the start of the
  file is in (its header and the manifest's first lines), the reply names the
  application and the version the manifest declares, with the version
  installed here (`manager` and no version for an NBT Manager release); `-`
  until then. Nothing of it is checked yet: it only lets the install screen
  name the package, with the installed application's own icon, from the
  start. The review that follows is of the verified package.
- Steps shown: an update Download, Decompress, Test; a new application
  Download, Decompress; a manager release Download, Move. The top bar is the
  steps done plus the current step's share.

## Update runs

"Update all" in the phone app sends several updates, with one approval on the
car.

- The phone announces the run: `POST /v1/companion/event` with
  `manager\tupdate-all\t<count>\n` (2 to 16 packages; `OK\n`, 400 for another
  count, 409 `ERR manager-closed\n` from the door). A manager before 0.32.0
  answers 400: the phone then sends its updates one by one, each reviewed.
- It then uploads the packages one after the other (`/v1/upload`), each once
  the one before has ended (`/v1/status`).
- The first is reviewed as always; its review says "Update 1 of N: Install
  approves them all" and `STATUS` carries `run:<index>:<total>`.
- Once the driver chose Install for one of the run's packages, each later
  package of the run that updates an installed application and asks for no new
  permission is approved by the worker as soon as it is verified: `STATUS` goes
  from "Checking the package" to state `3`, never `2`. A new application, an
  update that adds a permission and NBT Manager itself are reviewed as always.
- The run ends with its last package, ten minutes after its announcement, when
  the driver leaves a review without installing, or when another phone sends
  a package. A failed install does not end it.
- The car's result screen of a package is followed by the next package's
  download without a push while the run has packages left.

## Update batches

"Update all" in the phone app from NBT Manager 0.34.0: every package is sent
and checked first, then one review lists them all.

- The phone announces the batch: `POST /v1/companion/event` with
  `manager\tupdate-batch\t<count>\n` (1 to 16 packages; `OK\n`, 400 for
  another count or a manager before 0.34.0, then "Update runs"; 409
  `ERR manager-closed\n` from the door, 409 `ERR busy\n` during an install).
  A new announcement replaces a batch still receiving or at its review.
- It uploads the packages back to back (`/v1/upload`): each is checked as it
  arrives (signature, version, permissions) and kept, never installed yet.
  The upload's reply, then `/v1/status`, says `staged` once it is kept,
  `failed` when it is left out (its reason); the next is sent after either.
  Meanwhile `STATUS` (state `7` while one arrives, else `1`) ends with
  `recv:<received>:<count>`, the package being checked counted: the car
  shows one screen for the whole batch, its bar over every package.
  Only updates of installed applications join; NBT Manager must come last;
  an application sent twice is left out.
- After the last, the car shows one review: every package with its versions,
  then those left out, developer keys and new permissions; Cancel (the
  default) and Install all. `STATUS` is state `2` with no application, the
  batch digest (SHA-256 of the kept packages' SHA-256s, in order) and
  `batch:<kept>`; `BATCH` lists the packages. `/v1/status` says `verified`.
- `APPROVE <batch digest> normal` installs them one after the other, NBT
  Manager last, each checked again and installed only if its bytes are those
  reviewed. `STATUS` is state `3` for each with `run:<index>:<kept>`;
  `/v1/status` says `installing` with `<app> (<index> of <kept>)`.
- At the end `STATUS` is `4` "Updates installed" or `5`
  "Not installed: <apps>" (those that failed and those left out, once each),
  with `batch:<kept>:<installed>`, and `/v1/status` `installed` or `failed`. NBT Manager, when it came, starts again instead.
- The batch ends at its review's Cancel, ten minutes after its announcement
  while packages are still to come, when another phone sends a package, or
  after its last install; what it kept and did not install is removed.

## Application settings

A package may declare up to twelve settings, each a choice among a few values, with optional manifest lines after `sha256` and any bridge declaration:

```
setting=<key>|<label>|<default>|<choice>,<choice>...
```

The key is 1-16 of `[a-z0-9_]` and starts with a letter; the label is 1-24 printable ASCII characters other than `|`, without leading or trailing spaces; there are 1-6 distinct choices of 1-12 `[a-z0-9_-]`, and the default is one of them. Keys are distinct. Any other line, or a malformed setting, makes the manifest invalid; workers older than this format reject packages that declare settings. `tools/package.py --setting '<key>|<label>|<default>|<choices>'` adds one (repeatable).

The worker stores the declaration of the installed package in `state/<app>/settings.schema` (`NBTSETTINGS1`, then the `setting=` lines) when the application is provisioned and when an installation is confirmed healthy; a failed or rolled-back update keeps the previous declaration. If saving it fails after confirmation, the update stays installed and reports `Update installed; settings not updated`. The user's choices are in `state/<app>/settings` (`NBTVALUES1`, then `key=value` lines). A value applies only while the installed declaration still has its key and allows the value; otherwise the declared default applies, so values survive an update that keeps the setting. Both files are replaced through a `.next` file, synced and renamed. Offline bundles (`tools/prepare_bundle.py`) include the verified signed schema and default live snapshot.

`SETTINGS <app> live` is the optional annotated query: its reply is
`SETTINGS\t<count>\t<live|restart>` followed by the same setting fields. It
reports `live` only when the installed signed declaration grants `live-settings`
with the current provider; the manager's own settings return `restart`. An
application disabled until updated gets `restart`, with `+update` ("Disabled until updated"). Plain
`SETTINGS <app>` is unchanged. GUI settings counts use canonical decimal 0-12.

Provisioning creates private `data/<app>`; **`NBT_DATA_DIR`** is its validated
absolute path for every app launch, including health checks. App-owned data
survives executable updates and rollback. The reserved `settings` file is a
manager-written `NBTVALUES1` snapshot of all effective settings. `SET` first
persists authoritative choices, then updates the snapshot with one bounded
write, truncate and sync, keeping the inode. The snapshot is also refreshed at
provisioning, schema confirmation and live-app launch. Settings writes hold the
application transaction lock; the same worker refuses them during its update.

Bridge **1.0** apps granted **`live-settings`** receive **`NBT_SETTINGS_FILE`**,
the absolute snapshot path. `NBT_SETTING_*` still carries startup values. Apps
re-read the file on demand, keeping defaults or last valid values on failed or
malformed reads; `nbt_settings_values_read` in `src/sdk/settings_file.cpp`
provides this bounded reader. Snapshots are eventual: concurrent reads can see partial
or mixed records. A failed write/sync returns `ERR settings`; a late failure
may already have saved the durable choice, repaired on retry or next launch.
Snapshot targets must be private owned regular files with one link on the
managed filesystem. Package metadata selects neither snapshot nor data paths.
The signed manifest's total limit remains 2048 bytes, including all settings.

In the GUI, the controller's OPTION key (a gamepad's north button) on an application opens its settings (`SETTINGS <app> live`), which end with "Stop <app>" while it runs; holding the push on an application stops it while it runs (`STOP <app>`, after a 1.5 s bar titled "Stop <app>") and does nothing otherwise; the main menu's Settings, or OPTION on it, opens the manager's own (`SETTINGS manager live`). A live app's page says "Changes apply at once". Choosing a setting lists its values (the current one marked), of which one is saved with `SET`.

Applications therefore need no iDrive plugin of their own: the manager's main menu starts them, and their settings, and stopping them, live in the manager.

### App shortcut

iDrive's entries **App shortcut 1-3** (plugin/NbtManager.xml) each open one
application. `SET manager shortcut<n> <app>` assigns entry `n` (an application
takes one entry at most: assigning another frees the first), `SET manager
shortcut<n> off` frees it; `manager/shortcuts` holds one line per entry (an
empty line for none). `SETTINGS <app> live` adds `+shortcut<n>` to the mode
field of the application on entry `n`. `SHORTCUTS` answers
`SHORTCUTS\t<app1>\t<app2>\t<app3>` (empty for none) and `SHORTCUTS SET <a>
<b> <c>` (`-` for none) writes all three at once: Settings > App shortcuts
moves, swaps and clears entries with it (`ERR settings` for an application
twice, `manager` or an invalid id). The entries bear their applications'
names once applied: `manager/shortcut-names` holds what they were last named
after, `SETUP NAMES` copies `manager/shortcuts` there and runs `SETUP` (the
plugin's text database is rewritten, `nbt/model/plugin_texts.hpp`), and
`SETUP`'s reply ends in `\tnames` while the two differ. The GUI sends
`SETUP NAMES` before every `IDRIVE RESTART` it asks for, and asks to restart
on leaving App shortcuts after a change and when the list shows with
`\tnames`. `IDRIVE RESTART` first removes `state/manager/entries-guard`
(`plugin/entry_guard.hpp`). The plugin shows only the entries with an
application (RHMI property 3). A press spawns
`nbt-manager-launcher --shortcut<n>`: under the manager operation lock (1 s
at most) the known-good worker's `--shortcut<n>` asks a running application
to come back (`START`'s show, for an application granted `show` or `hold`)
and writes nothing; otherwise it writes `/dev/shmem/nbt-manager.shortcut`,
`<monotonic ms> open` (no application, or one that cannot come back by
itself) or `<ms> start <app>` (not running). The plugin, which polls it every
250 ms for 15 s after the press, opens the manager; the GUI shows "Starting
<app>..." with a spinner from its first frame instead of its list (keys but
BACK ignored) and, once its list is loaded, starts `<app>` as if chosen there
and writes `<ms> taken`; the list shows when the start fails or ends in the
background, or 15 s after. While an
open session holds the lock, the launcher writes `n` to
`/dev/shmem/nbt-manager.shortcut-pending` and that session's worker, which
looks every 250 ms, does the same.

### Autostart

The worker accepts `--autostart` as a one-shot dispatcher and `--host-auto <app>`
as its guarded detached host. It starts enabled applications through the same
recovery, user environment, readiness, lease and heartbeat contract as menu
starts. Repeated dispatch skips existing hosts without sending show. Dispatch
acceptance is asynchronous, like START; the host may subsequently reject a
busy, guarded or damaged application.

`state/<app>/autostart` is exactly `NBTAUTO1\nenabled=<0|1>\n`;
`state/<app>/autostart-guard` is exactly `NBTAUTOGUARD1\nfailures=<0..3>\n`.
Both use fixed path-policy kinds and durable `.next` write/sync/rename/barrier,
serialized by the app transaction lock. The host holds its lifetime lock and
increments the failure count **before** recovery and application launch. Only
10 seconds of readiness, heartbeats and the application's lease clear the count.
Failure, stop or host/power interruption before that point leaves the attempt
counted. Three consecutive unconfirmed attempts pause automatic starts.
Unreadable/malformed records fail closed; a manual START can repair a malformed
regular guard, while aliases and unsafe files remain refused. Manual START
resets the guard before attempting start/show; even an unsuccessful manual
attempt re-arms it. A late persistence error can already have saved the record;
retry and read it back. Settings and application data are untouched.

Boot: once per boot (the record `/dev/shmem/nbt-manager.autostart`, which an
iDrive restart keeps), 25 s after iDrive loaded it and after the door's job,
the plugin runs `nbt-manager-launcher --autostart` with iDrive's environment
(its preloads included: applications draw). The launcher takes the manager
operation lock (retrying for up to 10 s), verifies the known-good worker (the
active slot, or the previous one while a manager update is pending, so a boot
job never confirms a candidate), runs its `--autostart` and holds the lock
until that dispatch has ended (at most 15 s). No GUI opens. An open manager
session holds that lock for its whole life: when the launcher still cannot
take it after 10 s, it sets `/dev/shmem/nbt-manager.autostart-pending` to `1`
and the session's worker, which looks once a second, runs the same dispatch
and sets it to `0` (dev122: the manager was opened before the boot's start,
which then gave up).

GUI: an application's settings page shows **Start with the car** after the
settings its package declares (`include/nbt/gui/autostart_ui.hpp`).
`SETTINGS <app> live` adds `+autostart` to its mode field when the preference
is on, or `+autostart-paused` when it is on but three unconfirmed attempts
paused it; selecting the row sends `AUTOSTART <app> on|off` and reads the page
again. While paused the page says to start the application once by hand, which
resets the guard. A paired phone reads and switches the same preference with
`POST /v1/autostart` (the worker and the door), through the same code
(`src/worker/autostart_request.cpp`).

### Managed application isolation and fault quarantine

Active application executables started through `ProcessGroup::start` run inside
a per-child OS sandbox (`src/process/child_sandbox.cpp`): own process group
(`setpgid(0, 0)`, signaled as `-pid` when stopping), reset signal handlers and
signal mask, for a service a lowered scheduling priority (an application keeps
its host's and is stopped while iDrive is shown; `setpriority`, plus QNX
`sched_setscheduler(SCHED_OTHER)` and QNX APS partition `"nbt_apps"` lookup/join
when configured on the target), and bounded `setrlimit` caps (`RLIMIT_CORE=0`,
`RLIMIT_NOFILE=128`, `RLIMIT_FSIZE=128 MiB`, `RLIMIT_DATA=256 MiB`, plus QNX
`RLIMIT_AS=512 MiB` and `RLIMIT_NTHR=64`). Launcher, worker, GUI and
`LayerManagerControl` remain outside this sandbox. Privilege-drop (`dropUid`/
`dropGid`) and `chrootDir` fields are prepared in `ChildSandbox` (defaulting to
`-1` and `NULL`) until the car's `HmiMain3D` UID, `/dev/screen` ACLs, `0700`
storage directory permissions and `/opt/sys/lib` GLES2 DSO dependencies are
verified on hardware. Centralizing per-application `MostService` DSI clients into
a single worker broker and enabling `kOpenFromPhone`/CDS car-data preemption in
`plugin/phone_runtime.cpp` likewise remain target-gated.

`state/<app>/fault-guard` is `NBTFAULT1\nfaults=<0..3>\n` (`NBT_APP_FAULT_LIMIT = 3`,
`src/lifecycle/app_faults.cpp`). A host clears it once the application reaches
30 seconds of healthy operation, and `Worker::installNew`, `InstallSupervisor`
update confirmation, or `UNBLOCK <app>` clear it explicitly. Contract faults
(`result != 0`), crashes or early failures before 30 seconds of health, and
GUI-initiated `STOP <app> fault` aborts (when `surface.lock` fails to appear or
the user holds `BACK` for 2 seconds to escape) increment it under the application
transaction lock. Once 3 faults are reached (or if the record is unreadable or
malformed), `START <app>` replies `ERR quarantined` and the Settings page offers
`Unblock <app>` (`UNBLOCK <app>`).

## Manager settings

`SETTINGS manager` and `SET manager <key> <value>` use the same formats for the manager's own settings (`src/lifecycle/manager_settings.cpp`). They are not stored as a declaration: each one reflects, and changes, a file the manager already uses.

| Key | Label | Choices | Meaning |
| --- | --- | --- | --- |
| `debug_log` | Debug log | `off`, `on` | `manager/debug.log` exists. `on` creates it empty (mode 0600) and the worker logs from then on; `off` moves it to `manager/debug.log.1`, replacing the previous copy, so the last log can still be fetched, and every writer stops at its next line. A log file the writers would refuse (wrong owner, mode or type) makes both commands answer `ERR settings`. |
| `invert` | Invert knob | `off`, `on` | `invert=` in `manager/controller.conf` |
| `language` | Language | `auto`, `en`, `fr`, `de`, `it`, `es`, `zh`, `ja`, `cs`, `pl`, `pt`, `ru`, `ko`, `zh-TW` | The language of the manager's screen, one line in `manager/language` (mode 0600, replaced through `manager/language.next`); absent or invalid is `auto`. |
| `motion` | Animations | `off`, `on` | Whether the manager's screen moves by itself (cursor, bars, pictures): one line in `manager/motion` (mode 0600, replaced through `manager/motion.next`), absent or invalid is `on`. The GUI checks the file once a second; a screen application started while it is `off` gets `NBT_MOTION=off` (docs/app-bridge.md). Since 0.43.0. |
| `hud` | HUD / KOMBI | `off`, `6wa`, `6wb`, `6wb-nbt`, `j29`, `g30` | Display driver in `manager/hud`, off by default. See [the display bridge](docs/hud-bridge.md). |
| `hud_layout` | 6WA | `f20`, `f15`, `f30` | Layout for 6WA in `manager/hud-layout`. Defaults to F20. |
| `native_audio` | Native audio | `interrupt`, `media` | The head unit's audio connection applications' sound uses, one line in `manager/native-audio` (replaced through its `.next`); absent or invalid is `interrupt`. `interrupt` leaves applications on their own default, the browser's interrupting source 0xb8 (`eSRC_BROWSER`), which the car never turns below volume 25. `media` gives user launches `NBT_AUDIO_CONN=0x1d0` (`eSRC_BON_BROWSER_ENT`, the media player's online stream source, an entertainment source the car turns down to 0) and `NBT_AUDIO_A2I=input_stereo_0` (the io-amp input that source plays); the SDK's audio route builds that connection instead, and its audio output writes that input through A2I instead of the browser's libasound input (an application already running keeps its own until it starts again). The connection is kept out of the table iDrive reads while it is built (`docs/input-capture.md`, "The media connection"); the change applies to applications started after it, once nobody else plays (`docs/audio-mixer.md`). |
| `phone_open` | Open from phone | `off`, `on` | Whether a paired phone's wake request opens the manager (stopped car, no camera view; "Door and wake"); one line in `state/manager/phone-open`, absent is `on` (before 0.15.0 the plugin never opened it). |
| `release` | Hand back controller | `off`, `on` | `release=` in `manager/controller.conf` |
| `theme` | Theme | `auto`, `bmw`, `mini`, `supra` | The colours and shapes of the manager's screen, one line in `manager/theme` (mode 0600, replaced through `manager/theme.next`); absent or invalid is `auto`. `auto` follows the car's make, read from `[General]` in `/var/opt/conn/carplay/carplay.ini` (`OEMIconLabel`, then `OEMIcon`, then `Manufacturer`: Toyota is `supra`, MINI `mini`); a car without that file, or of another make, shows `bmw`. The GUI checks the file once a second, so a change shows at once. |

`SETTINGS manager` lists `debug_log`, `invert`, `release`, `native_audio`, `theme`, `motion`, `hud`, `hud_layout`, `phone_open` and `connection`. `SET` also
takes `language`: `language` has more choices than a
declaration allows (six), so listing it would make phone apps that check that
limit reject the whole reply. The GUI has its own Language screen for it.

The controller values reported are those in effect: the defaults when `controller.conf` is absent or invalid. Changing one writes the complete configuration in effect, every key included, through `manager/controller.conf.next` (synced, then renamed), so keys set with the desktop installer keep their values and an invalid file is replaced by the defaults plus the change. The GUI reads the controller configuration when it starts, so changes apply the next time the manager opens. Instances and key slots stay with the desktop installer.

Managed executables are invoked with `--ready-fd 3 --lease-fd 4`. Before signalling readiness, an executable takes a shared POSIX read lock on descriptor 4 and keeps it for its lifetime. It writes the byte `R` to descriptor 3 at least once every three seconds, sends its first `R` within five seconds, and exits if the pipe closes. The environment holds `NBT_LAUNCH`, declared bridge grants (above) and the settings: `NBT_LAUNCH=user` when its host started it from the menu, when it may take the screen and the controller until the user leaves it, and `NBT_LAUNCH=check` for the health check of an update, when it must leave the controller to the manager (input it took would end the check). Each declared setting is `NBT_SETTING_<KEY>=<value>`, the key in capitals; a setting whose files cannot be read is left out and the application uses its own default. The worker verifies that the child owns the lock and receives heartbeats. The five seconds count from the executable's start, the three from the last `R` its host read; when whoever watches it (its host, the worker's health check, the launcher for the GUI) was itself held up for more than a second (a slow disk, a MOST request, the whole unit standing still), the three seconds start again and that time does not count towards the five (`NBT_PROCESS_AWAY_MS`), so neither an `R` read late nor one that could not be sent counts against the application. An application update is confirmed after 3 seconds of continuous healthy operation (`NBT_UPDATE_CHECK_MS`; 10 seconds before 0.32.0), a manager update after 5 (`NBT_MANAGER_CHECK_MS`; 10 before 0.59.2). The `NBTFoundry/sdk` library implements this contract for applications. A payload with the SDK's NBT ABI note (bridge `runner`, docs/app-bridge.md section 8) is not executed itself: the host and the health check start the release slot's `nbt-runner` with the same descriptors and environment and `--nbt-payload <path>` after the two descriptor arguments; the runner keeps this contract for it.

## Manager GUI controller

`src/gui/ui_controller.cpp` and the phone helpers are I/O-free controllers.
The GUI host passes controller events and private worker replies, then renders
the view. Push on an application starts it; OPTION opens its settings; holding
the push for 1.5 seconds stops it while it runs (the hold dialog appears after
0.5 seconds) and does nothing otherwise. Applications
keep running after the manager closes. Settings expose declared choices,
Stop while running, and Uninstall. Local and phone-requested uninstall both
default to No. Phone requests name the requesting phone.

The manager's Settings open on six sections (`src/gui/settings_sections.cpp`):
Display (Theme, Language), Controller (Invert knob, Hand back controller),
Sound (Native audio), Phone (Open from phone, Pair a phone, Paired phones),
App shortcuts, and Maintenance (Debug log, Status, Self test, Tools); a
setting the GUI does not know shows under Maintenance.

The main menu lists the applications, then Settings; a paired phone's upload is
reviewed from it (there is no separate Install or update entry). The manager's
Settings end with Language, Pair a phone, Paired phones (remove one with No
focused), Status (local only, no worker request: the capture shim, the MOST
controller input, the gamepad and the last error; Test the gamepad shows its
buttons, sticks and triggers and leaves on the iDrive controller's BACK only)
and Tools (local only until a request: Restart head unit, which asks and sends
`IDRIVE RESTART`, and Enable SSH, which asks and sends `SSH ENABLE`; both return
to the menu, [docs/system-tools.md](docs/system-tools.md)).
Pair a phone opens a session for the car's Wi-Fi details, then a 60-second
window, and shows only the Wi-Fi QR. A signed pairing request replaces that code
with the phone name and the six digits, drawn large on a highlighted panel, with
No focused. A paired phone's wake request opens the manager ("Door and wake").

The screen shows English, French, German, Italian, Spanish, Simplified or
Traditional Chinese, Japanese, Czech, Polish, Portuguese (Portugal's), Russian
or Korean (`src/gui/text/<code>.txt`, `nbt/model/language.hpp`). Language
lists Automatic, then each language by its own name; choosing one sends `SET
manager language <code>` and, on `OK`, shows it at once. Automatic follows
iDrive: the iDrive plugin reads car data `vehicle.language` and writes its
number to `/dev/shmem/nbt-manager.language` (`NBTLANG1\nvalue=<n>\n`, a private
record as the wake records); the GUI reads the setting when it starts and the
record once a second. iDrive's numbers are mapped as 1 German, 2 and 3 English,
4 and 16 Spanish, 5 Italian, 6 and 15 French, 10 (Taiwan), 25 and 26 (Hong
Kong) Traditional Chinese, 11 Simplified Chinese, 12 Korean, 13 Japanese, 14
Russian, 17 and 24 (Brazil) Portuguese, 18 Polish, 28 Czech; any other language
(Dutch, Slovak, ...) or no record shows English. The worker keeps speaking English: the GUI
translates its known STATUS messages (the `w_` texts of `src/gui/text/en.txt`)
and shows others as sent. Application names, their declared setting labels and
status labels are shown as the application gives them. The debug log is in
English, but for the message logged with a screen change, which is as shown.

A signed upload is reviewed regardless of whether the driver selected the
waiting screen. Review defaults to Reject; Install is the one confirmation and
approves at once, an older version too (the review shows both versions;
before 0.20.2 an older one needed "Install, even if older"). `APPROVE` is emitted
only from controller input, bound to the digest in the latest verified STATUS.
Package changes require a new review. Only the private channel can confirm
pairing or uninstall. `src/gui/phone_ui.cpp` keeps background phone queries in
the same poll cycle as the existing one-second application refresh.

The GUI reads the iDrive controller over MOST ([docs/controller-input.md](docs/controller-input.md)). Without that input it remains a preview that lists applications and closes by itself. `--open` always runs the GUI with a heartbeat deadline of three seconds, which starts again when the launcher itself did not run for more than a second (`away <n> ms` in the debug log). GUI commands have a reply timeout of 15 seconds, for a worker that waits for a slow disk, the first `LIST` after the start 5 seconds (`SESSION` needs them while the worker coordinates MOST `0xA0.03` Wi-Fi Direct readiness with a 10-second internal deadline), and the worker answers lifecycle requests without waiting for applications to exit; installation still copies the executable within the worker loop, and its duration on target storage needs validation. The session listens on `wfd0`, the car's Wi-Fi Direct group (172.16.222.1), port `8080` (`apps/manager/main.cpp`): before returning pairing details on `wfd0`, `WifiDirectController` verifies `WLANState3` (`0xC10`), enables `0xA0.03` via `SelectWLANState3` (`0xC11`) only if disabled (restoring it on `CANCEL`, expiry or shutdown), verifies a visible SSID in `WLANConfiguration` (`0xC12`) with passphrase fallback from `WFDPass.conf`, and checks that `wfd0` is up with an IPv4 address. CarPlay (`0xA0.01` / `uap0`) is never modified. Pair a phone shows a Wi-Fi-only code for that group; packages and management requests use signed /v1/ routes.

The manager GUI accepts `--ready-fd`, `--lease-fd` and `--worker-fd` from the
launcher. It holds the lease and emits a heartbeat only after the worker
handshake and an answered `LIST` request. It repeats `LIST` while the channel
is idle. Any answer in time counts for the heartbeat, the first one too: a
worker that answers `ERR list` is alive (up to 0.57.1 that first answer ended
the GUI, and the launcher started both again for good, NBTFoundry/manager#18).
A reply the GUI cannot read to a request it sends by itself (`LIST`,
`RUNNING`, `STATUS`, `PROGRESS`, `PHONE STATUS`, `SETUP`, `FILES USB`) never
ends the worker either: the lists show "Cannot list applications" with Retry,
the others keep what the last good reply showed, and the debug log says so
once. The GUI exits with status 1 if the worker stops responding or closes the
channel, or sends a malformed reply to the driver's own request. The idle `LIST` waits 15 s,
as the menu's own requests do (2 s up to 0.60.3). The
launcher stops the worker and restarts both. The GUI also exits when the readiness
pipe closes. The ordinary unsupervised preview closes after 15
seconds; the supervised preview currently closes after 45 seconds.

The launcher restarts an abnormally exiting or unresponsive GUI after 0.5, 1 and
2 seconds. Three consecutive restarts exhaust the restart budget; during a
candidate trial this restores the known-good slot. The budget is recorded in the
`NBTMSTATE2` manager state as `restarts` and `restart_epoch`, expires after 60
seconds, and clears after 60 seconds of ready stable operation or candidate
confirmation. `NBTMSTATE1` remains readable and gains zeroed restart fields when
rewritten. Fatal GUI signals append a bounded record to `manager/crash.gui` and,
when enabled, the debug log; the launcher reports the marker before restarting,
and the next GUI removes it and displays a recovery notice.

A profile at `trust/apps/<id>.conf` contains exactly:

```text
NBTAPP1
compat=demo-1
```

Application packages are verified against the apps key bundled with the manager (`nbt/apps_key.hpp`); the manager never writes `trust/keys/`; keys found there, from older installations, are ignored and removed with their application. The active executable is `apps/<id>/bin/app`. The `state/<id>/installed` record tracks the active digest, version, sequence, highest accepted sequence and any bridge requirement. Profiles, keys and records are provisioned locally and are never supplied as package destinations.


## Paired-phone HTTP protocol 1

The worker serves port 8080 while its GUI runs; `nbt-managerd --door` serves
8081 from boot. Both bind to the address on `wfd0`, and also, independently, to
the one on `uap0` (the CarPlay hotspot, 172.16.224.1) at the same port, so that
a phone wireless Android Auto keeps on the hotspot reaches them there. A request
signs the address it was sent to, and a pairing or status reply names the
address and BSSID of the interface it came through. The host-test build permits
loopback. Every response is `text/plain`, `Cache-Control: no-store`, and closes
the connection. No HTTP route approves an action, starts/stops an application,
or serves a web page. Previous bearer routes are rejected.

### Keys, encoding and request signatures

A phone uses a separate P-256 key for each car. A public key is the 65-byte
SEC1 uncompressed point (`04 || X || Y`), encoded as 130 lowercase hex digits.
The key id is SHA-256 of those 65 bytes, encoded as 64 lowercase hex digits.
Phone names are printable ASCII, 1-32 bytes, without tabs, `|`, or leading or
trailing spaces. The car stores at most four phones.

`GET /v1/nonce` is the only unsigned request. It returns `NBT-REQ-1\n` and
`X-NBT-Nonce: <64 lowercase hex digits>`. All other requests carry exactly one
of each header:

```
X-NBT-Key: <key id>
X-NBT-Nonce: <nonce>
X-NBT-Signature: <DER ECDSA signature as lowercase hex, 8-72 bytes>
```

The phone signs the SHA-256 of this exact ASCII text with ECDSA P-256/SHA-256
(including its final LF):

```
NBT-REQ-1\nMETHOD\n/v1/path\nIPv4:port\nnonce\ncontent-length\nsha256(body)\n
```

METHOD is uppercase GET or POST; the path is the literal route without a query,
escaping or trailing slash. Host is the listener's exact numeric IPv4 and port,
and must match the HTTP Host header. Length is unsigned decimal with no leading
zero except `0`; body SHA-256 is lowercase hex. GET signs the empty body's hash
and length zero. POST requires Content-Length; upload uses
`application/octet-stream`, and all other POST routes require `text/plain`.
There is no chunking, compression, Origin or Authorization header. Duplicate
recognized headers, folded fields, overlong fields and encoded routes fail.

Every reply supplies the next nonce when the pool has capacity. Use that nonce
for the next request and serialize requests on each connection/action. The car
keeps at most 32 outstanding nonces, valid for 60 seconds. A nonce is consumed
before body reception and cannot be reused, even after a failed signature.
The worker and door have independent pools; signatures bind their host/port.
At most 120 signature attempts per minute are admitted by each listener. A full
nonce pool returns 503 without a replacement nonce; retry after expiry.

The worker's slow steps run on its job thread, one at a time, so that it keeps
answering the GUI (which pings it every second with a 2 s timeout) and the
phones: a package's verification, an install's copy (a new application's and an
update's) and `SETUP`. Meanwhile `STATUS` reports state `6` "Checking the
package" or `3`, and new sessions, uploads, `START`, `STOP` and removals are
refused. The debug log records each step's duration ("verification test: 812
ms").

The worker hashes an upload while receiving it into bounded private staging.
Only after its exact length and signature verify does it enter the install
session and verify the signed package. An invalid signature cannot replace an
existing reviewed package or alter installed state. The staging cap is
64 MiB + 4096 bytes (`/v1/files/data`: 1 GiB + 4096 bytes, a file for an
application's folder, written to it as it arrives); all other bodies are at
most 2048 bytes. There are four
connections, a 5-second header deadline, a 15-second inactivity timeout and a
total request deadline of 10 minutes plus 1 ms per KiB of body. Each request owns its connection; no pipelining.

### Routes and replies

| Route | Body | Success body / behavior | Door |
| --- | --- | --- | --- |
| `GET /v1/nonce` | empty | `NBT-REQ-1\n`, next nonce in header | Yes |
| `GET /v1/apps` | empty | `APPS\t<count>\n`, then `id\tversion\tsequence\t<0\|1 running>\n` per app (0-64; phone apps up to 0.12.0 take 16); an application whose installed record cannot be read is listed as `unknown`, sequence `0`, so the others stay and it can be uninstalled | Yes |
| `POST /v1/settings/read` | `app\n` | `SETTINGS\t<count>\n`, then `key\|label\|value\|choice,choice\n` per setting | Yes |
| `POST /v1/settings/set` | `app\tkey\tvalue\n` | `OK\n`; declared choice applied under the app transaction lock, without a car prompt | Yes |
| `POST /v1/autostart` | `app\n`, or `app\t<on\|off>\n` | `AUTOSTART\t<off\|on>\t<ready\|blocked>\n`, or `OK\n` once saved (the pause stays until a start by hand); 400 for anything but an installed application and `on`/`off`, 409 while it is being updated ("Autostart") | Yes |
| `GET /v1/manager` | empty | `MANAGER\t<version>\t<sequence>\t<formats>[\t<platform>]\n` (see "Manager updates from a phone") | Yes |
| `POST /v1/wake` | empty | `WAKE\t<opening\|open\|busy\|moving\|off>\n` | Only |
| `POST /v1/pair` | below | HTTP 202 `PAIR\tpending\t<6 digits>\n`; local confirmation required | No |
| `POST /v1/upload` | complete `.nbt` package or `.nbtr` release, or an `.nbtd` patch | HTTP 202 `STATUS\twaiting\tChecking the package\n` while the worker verifies it on its job, then `verified` or `failed` (`full` after a patch it cannot use: "Patch updates") through `/v1/status` (`STATUS\tverified\tReview and confirm on the car\n` when it was verified at once); HTTP 400 for an upload that is no application package | No |
| `POST /v1/remove` | `app\n` | HTTP 202 `STATUS\twaiting\tConfirm uninstall on the car\n`; local No/Yes prompt | No |
| `GET /v1/status` | empty | `STATUS\t<state>\t<message>\n`, scoped to this key's last action | No |
| `POST /v1/logs/app` | `app\n` | The application's log as raw bytes (below); empty when it has none | Yes |
| `POST /v1/logs/system` | empty | `sloginfo` output, its newest 8 MiB as raw bytes; one at a time (409) | Yes |
| `POST /v1/logs/manager` | empty | NBT Manager's debug log, `debug.log.1` then `debug.log`, the newest 4 MiB of each, raw; empty while the debug log is off | Yes |
| `POST /v1/logs/clear` | `app\n` | `OK\n`; the application's log emptied, `output.log.1` removed | Yes |
| `POST /v1/crashes` | empty, or `app\n` (`manager` too) | `CRASHES\t<count>\n`, then `app\tslot\treport\ttime\tversion\tended\n` per crash report, newest first: all applications' newest 16, or that application's ("Crash reports") | Yes |
| `POST /v1/crashes/read` | `app\tslot\n` | The report as raw bytes; 409 when that slot holds none | Yes |
| `POST /v1/crashes/clear` | empty, or `app\n` | `OK\n`; all reports removed, or that application's | Yes |
| `POST /v1/files/list` | `app\t<after>\n` | `FILES\t<count>\t<used>\t<quota>\t<largest>\t<free>\t<more>\t<extensions>\n`, then up to 20 `name\tsize\n` after `<after>` | No |
| `POST /v1/files/put` | `app\tname\tsize\tsha256\n` | `OK\n`; the file is admitted and this phone holds a 60-second ticket for its bytes | No |
| `POST /v1/files/data` | the file announced, `application/octet-stream` | `OK\n` once stored; from the ticket's phone, of its size and SHA-256 | No |
| `POST /v1/files/remove` | `app\tname\n` | `OK\n`; deleted at once, without a car prompt (the phone app asks) | No |
| `GET /v1/keys` | empty | `KEYS\t<count>\n`, then `key-id\tname\tadded\n` per developer key, newest first (see "Developer keys") | Yes |
| `POST /v1/keys/add` | below | HTTP 202 `STATUS\twaiting\tConfirm the key on the car\n`; local No/Yes prompt; 400 for a malformed or weak key, 409 for a key already there or a ninth key | No |
| `POST /v1/keys/remove` | `key-id\n` | HTTP 202 `STATUS\twaiting\tConfirm on the car\n`; local No/Yes prompt; 404 for an unknown key | No |
| `POST /v1/companion` | `app\n` | `COMPANION\tready\n` then the application's page, or `COMPANION\toff\n` while its process does not run or has no page; 404 for an application not installed or without `companion` ([docs/companion-bridge.md](docs/companion-bridge.md)). `manager\n` (since 0.12.0; 400 before): NBT Manager's own page while App Manager is open, `COMPANION\toff\n` from the door: a sequence that changes with each self test and when one starts or ends, the toggle `selftest` (`1` while a self test runs, ten minutes at most) and the button `selftest-start` ([docs/self-test.md](docs/self-test.md)) | Yes |
| `POST /v1/companion/event` | `app\tid\tvalue\n` | `OK\n`; 409 while its process does not run, 400 for a malformed event, 404 as above. `manager\tselftest-start\t\n`: the open manager's screen starts the self test within a few seconds, as Settings › Self test › Start does, from its list, a settings page or a result; 409 with `ERR manager-closed\n` (the door) or `ERR busy\n` (an install, a transfer or a test under way). The screen drops the request after 5 s when it cannot start (an application shown): the page's toggle then stays off | Yes |
| `GET /v1/theme` | empty | `THEME\t<bmw\|mini\|supra>\n`: the theme the car's screen shows, the `theme` setting or with `auto` the car's make ("Manager settings"). A manager without the route answers 400 or 404: the phone app then shows its BMW theme | Yes |
| `GET /v1/selftest` | empty | The last self test's report as the car keeps it, under 4 KiB: `SELFTEST1\t<unix time>\t<manager version>\n`, then `<group>.<check>\t<p\|f\|s>\t<detail>\n` for every check; `SELFTEST1\tnone\n` before the first ([docs/self-test.md](docs/self-test.md)) | Yes |

The files routes refuse with `ERR <reason>\n` and an HTTP status that says
which ([docs/files-bridge.md](docs/files-bridge.md)).

Application sequences are decimal uint64 values; preserve them without floating
point conversion on the phone. Lists have at most 64 installed applications and
settings have at most 12 entries, each with at most six choices. The reserved
application `manager` is unavailable through the HTTP settings/remove routes.

Pairing body (exact ordered fields, final LF required):

```
NBTPAIR1
name=Pixel
key=<public key hex>
```

It is signed by the proposed key and accepted only while Pair a phone is open.
Both displays derive the six digits as
`uint32_be(SHA256(nonce_bytes || public_key_bytes)[0:4]) mod 1000000`, padded
with leading zeroes. The pairing window and pending removal expire after
60 seconds. Pairing status can be read with the proposed key while awaiting or
reporting refusal; successful pairing immediately requires the stored key, so
forgetting it revokes status access too.

After car confirmation, pairing status is:

```
STATUS\tpaired\tPhone paired\nCAR\t<bssid>\t<IPv4:port>\n
```

BSSID is the six-byte Wi-Fi group interface MAC, lower-case colon-separated.
The phone already has the SSID/passphrase from the scanned Wi-Fi QR; it stores
those plus this identity/address only after success. Missing interface identity
prevents pairing. The loopback fixture uses `02:11:22:33:44:55`.

Other status states are `waiting`, `verified`, `installing`, `installed`,
`removed`, `failed`, `cancelled`, and `expired`. A result is retained for five
minutes, extended while installation runs. Messages are bounded display text;
the phone must decide behavior from the state, not message wording. A key
cannot inspect another key's action. A later accepted action replaces the
previous result. A reviewed or installing package and pending confirmations
block a competing upload/removal.

### Developer keys

A developer key lets a developer install and update their own applications
with a key of their own: an RSA-3072 key with exponent 65537, the same kind as
the apps key. A paired phone adds or removes it, and the driver confirms on
the car. The car keeps at most eight, in `trust/developers/<key-id>.conf`
(`NBTDEV1`: name, the DER key in hex, the time it was added).

The key id is the SHA-256 of the key's DER SubjectPublicKeyInfo (`openssl pkey
-pubin -outform DER`), in lowercase hex; its first 16 digits are the
fingerprint both the car and the phone show. Add-key body (exact ordered
fields, final LF required), the key in lowercase hex, canonical DER:

```
NBTKEY1
name=Alice
key=<DER key hex>
```

Names follow the phone name rules. After the driver's answer, `/v1/status`
reports `key-added`, `key-removed`, `cancelled`, `expired` or `failed`.

A new application installs when its package is signed by the apps key or by
one of the developer keys; the apps key is tried first. Its profile then names
the developer key (`signer=<key-id>` after `compat=`), and only packages signed
by that same key update it: neither key updates the other's applications. The
review on the car names the developer (`Developer key: <name>`). Removing a
developer key leaves its applications installed and running; their updates
fail with `signing key removed from this car` until the key is added again.

### Logs

An application host makes the application's standard output and error a
pipe and copies it into `state/<app>/output.log`, always, not only while
the debug log is on. At 64 KiB the file moves to `output.log.1`, so an
application keeps at most 128 KiB. The host syncs it to disk on a thread of its own, so a
slow disk never holds up its watch of the heartbeats. The host adds its own lines:

```
--- 2026-11-16 10:42:03 started v1.2 (pid 412)
--- 2026-11-16 10:42:05 ended by signal 11 (SIGSEGV, invalid memory access)
```

Other endings are `exited with status <n>`, `stopped by the manager`,
`stopped: it did not signal ready (write 'R' to fd 3) within 15 s`,
`stopped: no heartbeat ('R' on fd 3) for 3 s`, `stopped: it wrote something
other than 'R' to fd 3`, `stopped: it closed fd 3 or released its lease on
fd 4 but kept running`, and a start the host refused (`cannot start: bridge
grant refused` and the like).

An install's health check (the worker runs the new version for up to 45 s
before confirming it, without a host) writes to the same log: its
output, then `install check of <version> started (pid <n>)`, how it ended if
it ended as above, and `install check passed` or `install check failed`
(after `not healthy within 45 s` when it ran too long, or `install check of
<version>: cannot start (error <n>)`). So an application that was installed
but never started already has a log.

Times are the car's local clock. Output an
application buffered but had not written when it crashed is lost: write
diagnostics to stderr, or flush stdout. The host syncs its notes to flash at once
and output within a second: the car's file system otherwise loses recent writes
when iDrive restarts. Applications keep no log files of their
own: the manager rotates, serves and clears this one (nbt-doom logs to stderr
only since its commit `c1e446a`).

`POST /v1/logs/clear` empties `output.log` in place, so the running host keeps
appending to it, and removes `output.log.1`.

`POST /v1/logs/app` replies with `output.log.1` then `output.log`, raw (any
bytes; not limited to printable ASCII), at most 256 KiB. `POST
/v1/logs/system` runs `sloginfo` into an unlinked file in `/dev/shmem` while
the worker carries on; the reply waits for it (at most 10 s) and carries
its newest 8 MiB. The car's slogger keeps a 1 MiB ring, about 5 MB of text.
Both replies are streamed, so their `Content-Length` exceeds the 4 KiB of
other replies; a phone saves them to a file instead of reading them as text.
Failures to inspect or seek an opened log return 503. With the manager's debug
log on, each application-log request records missing files or the byte counts
to send, and read failures with errno. The host reports open, stat, write,
sync and rotation failures once per operation per host in the same debug log.
If rotation fails, it drops the new chunk and retains the existing log within
its size limit.

### Crash reports

A crash leaves a report of its own beside the logs: `state/<app>/crash.<slot>`,
or `state/manager/crash.<slot>` for NBT Manager itself, five slots per
application. A new report takes an empty slot, else the oldest report's; its
number is one more than any kept. It is written as `crash.next`, synced and
renamed over the slot, so a phone reads only whole reports. Rotation of the
application log never touches it: what a crash left stays until five later
crashes of the same application, a clear from the phone, or an uninstall
(which removes `state/<app>`).

What counts as a crash, by who sees it:

- An application's host: an end by a signal, a broken contract (no ready byte
  within 15 s (5 s before 0.60.10), no heartbeat for 3 s, anything but `R` on fd 3, fd 3 or the lease
  given up), or exit status 124 or more (nbt-runner: 124 a hung guest, 125 a
  payload that did not load, 126 one that cannot run, 128 + the signal that
  ended a guest). An exit with another status is the application's own doing
  and stays in its log only; so does a stop by the manager.
- The install health check (above), by the same rule, as `Started: install check`.
- The launcher: any end of the GUI or the worker other than the user closing
  the manager (a signal, a status, a missed heartbeat).

A report is text. A header of `Key: value` lines ends at the first empty line;
sections, each a title line ending in `:` and its text, follow:

```
NBT Manager crash report
Application: doom
Version: 1.0.23
Sequence: 1000023
Report: 3
Time: 2026-11-22 14:03:11
Started: by hand
Process: 412
Ran: 73.4 s
Ended: ended by signal 11 (SIGSEGV, invalid memory access)
NBT Manager: 0.3.1 (sequence 3001)
Firmware: NBTevo_Y21432J
Car ID: 5f0c9a3e71d24b86a0e1f3c27d9b4e58

Its output and its host's notes, the end of this run:
--- 2026-11-22 14:01:58 started 1.0.23 (pid 412)
...
[doom] FATAL sig=11 code=1 addr=0x0 pc=0x... lr=0x... sp=0x... stage=render
[doom] pc in /var/opt/nbt-manager/apps/doom/bin/app+0x3e8dc (R_DrawColumn+0x1c)
--- 2026-11-22 14:03:11 ended by signal 11 (SIGSEGV, invalid memory access)

The system log's newest fault lines (sloginfo, any process):
Nov 22 14:03:11 ... run fault pid 412 tid 1 why 11 what 1 ip 0x8104 ...
```

`Time` is the car's local clock; `Started` is `by hand`, `autostart` or
`install check`; `Sequence`, `Started`, `Process` and `Ran` are left out when
unknown, and `NBT Manager` from the manager's own reports. `Ended` is the note
the application log has. `Firmware` is the head unit's software build, the
first line of `/opt/sys/etc/nbt_version.txt` (`docs/head-unit-builds.md`; left
out when it cannot be read). `Car ID` is a random number the first report picks and
keeps in `state/manager/car-id` (32 hex digits; a damaged one is replaced), the
same in every report of this car and nothing about the car itself: a phone
sends a hash of it, never the number, so crash reports of one car can be told
apart from others' (left out when it cannot be read or saved). The output section holds the run's newest 32 KiB
(what the application wrote and its host's notes), kept in memory by the host,
so it is there even when the application log could not be written. Only an end
by a signal (or a status of 128 or more) adds the system log section: once the
application's locks are released, so it no longer counts as running, the host
runs `sloginfo` for at most 10 s and keeps the newest 8 lines that tell of a
fault (the dumper's `run fault pid`, the process manager's `terminated SIG`),
from any process, since a guest's pid is not the host's to know. The
manager's own report holds the GUI's crash record (`manager/crash.gui`), the
last stage the GUI reached (`[manager] stage: <stage>`, with the launcher's
fault after it: `(heartbeat)`, `(lease)`, `(not-ready)`, `(protocol)`) and,
while the debug log is on, its newest 16 KiB. Every report is a regular file
of mode 0600; failures to write one go to the debug log and stop nothing.

The stage is read once the GUI has ended. After a lost heartbeat the launcher
stops the GUI first, so one that was only held up closes and leaves
`closing.done (<step>) (heartbeat)`: `<step>` is where the stop found it
(`run.frame`, `run.volume`, `closing.screen`, ...; `run.wait`: waiting for
input, so it had just come back or the launcher was late). A bare
`closing.done (heartbeat)` is a GUI that had closed and did not exit. Any other
stage is where a GUI that never came back was killed. In a report that ends
`exited with status 1`, `<step>` is the step that failed. Managers up to 0.51.1
left the bare form in every case.

`POST /v1/crashes` reads only the headers (the first 1024 bytes of each
report); `time`, `version` and `ended` are printable ASCII without tabs, at
most 19, 48 and 80 characters. Listing all applications orders by time, then
report number, and keeps the newest 16; listing one application orders by
report number. A phone app shows the list and reads a report when the user
opens it. Managers before these routes refuse them as unknown: 400
`ERR invalid-request`.

HTTP errors: 400 malformed route/body/package, 403 authentication or unavailable
door route, 409 busy/invalid choice/capacity, 429 wake rate limit, 500 local I/O,
503 temporary network/nonce/store unavailability. Error bodies are fixed codes;
clients must not display raw native errors or log signed requests/credentials.
Some failures close the socket without a reply. Reconnect, obtain a nonce and
read status before proposing another action. The phone exposes no approval UI.

### Door and wake

The plugin asks the stable launcher for `--door` 15 seconds after initialization.
The launcher verifies the known-good slot (previous while a trial is pending)
under its operation lock, starts that worker and waits for a private READY
handshake before releasing the lock. The door itself holds no manager operation
lock; a separate shared-memory lifetime lock prevents duplicates. It waits for
wfd0 addressing and refreshes only its `nbt-door` packet-filter rules (`nbt-door-uap0`
for the hotspot) every ten seconds. Three unsuccessful starts exhaust the per-boot shared-memory guard;
60 seconds of healthy liveness re-arms it. No trial is confirmed by this mode.

A signed wake is limited to one new marker per 30 seconds. Repeating it during
that interval reads the same marker's outcome, so a phone asks again once a
second to follow it. The plugin polls the fixed private shared-memory marker
every second, reads Open from phone (absent is on), and opens the manager only
if speed is known, zero, and no older than three seconds (else `moving`);
iDrive surface 256 is alone on the HMI layer and the graphical context is
fresh and no camera view: contexts 692 and 1023, or a widget naming `Camera`;
nor reverse gear or park assist (`driving.gear` 2, `sensors.PDCStatus` 1)
(else `busy`). A `GFXIDENTIFIER_INVALID` widget is any screen without a
focused one (context 1171, Media/Radio) and opens; text outside printable
ASCII (a menu title in the car's language) reads as `?`. It opens through the
menu entry's path, starting with event 51 (back to the entry's list) and then 52, since iDrive can be on
any screen. The marker says `opening` until the manager is on the panel,
then `open`; after 20 s it says `busy` and a manager iDrive never held is sent
aside. A manager already shown answers `open` at once.

CDS subscriptions are change-driven, so the plugin also calls
`cdsGetPropertyAsync` once a second with the same delegates. Each outcome is
in the optional debug log (`phone wake <state>: <why> (speed <n>, screen
<context>, gear <n>, PDC <n>)`, -1 unknown); no on-road wake test is required.

Shared signing examples are `tests/phone-signing-vectors.tsv`, checked by the
C++ `phone-test` and intended for the mobile Jest suite. `tests/phone_client.py`
is a software test phone for the real host worker, not a car approval channel.

## Application language

From 0.21.0, every application launch receives `NBT_LANGUAGE` with the effective
manager screen language (`en`, `fr`, `de`, `it`, `es`, `zh`, `ja`; since 0.56.0
also `cs`, `pl`, `pt`, `ru`, `ko`, `zh-TW`). The Language
setting overrides iDrive; Automatic follows its plugin record with English
fallback. This applies to user launches, services and health checks. It is a
snapshot; restart an application to apply a later language change. No capability
is needed. Older managers omit it; applications default to English.

### App-owned presentation

Application packages may include `nbt/icon.png` and `nbt/name.txt` in the signed
asset archive. `tools/package.py --icon release/icon.png --name "My app"` adds
these entries before other assets. Their paths are reserved for presentation;
explicit asset folders must not collide with them. Icons are non-interlaced,
256 x 256, 8-bit RGBA PNGs, at most 128 KiB. Names are 1-64 printable ASCII
characters, without outer spaces, optionally terminated by a newline.

The Manager reads installed presentation from the active assets, so updates and
rollback change the executable and presentation together. A missing or unreadable
icon uses the app name's initial; a missing name uses its id. The GUI caches
bounded decoded images by the installed assets digest. A verification task reads
only the reserved entries into bounded memory, validates the entire asset stream
and its digest, and atomically writes one optional preview bound to the verified
package SHA-256. The review, progress, and success screens retain that identity.
Presentation never changes the locally approved digest or package trust policy.

A paired phone may `POST /v1/apps/icon` on either listener, with the signed text
body `<app>\t<installed-sequence>\n`. The response is the installed PNG as an
`application/octet-stream` file, at most 128 KiB. A missing icon/app returns 404,
a different installed sequence or app being updated returns 409, and an invalid
request returns 400. This route reads only the reserved icon path. Older Managers
return an unsupported-route error. The phone caches it by car, app, and sequence.

## USB phone transport 1

USB phone access uses the same worker routes, P-256 keys, nonces, upload staging,
verification and local approvals as the paired-phone HTTP protocol above. The
head unit hosts Android Open Accessory with manufacturer `NBTFoundry`, model
`Manager`, version `1`, and its random `state/manager/car-id` as the serial hint.
App Manager must be open; USB phone access holds the cooperating AOA ownership
lease until Release USB or manager exit. Wired Android Auto uses that same lease.
A Manager phone already in accessory mode when the listener starts is used as it
is. After a bridge host releases USB, the listener resets an Android phone still
in that host's accessory mode once and negotiates Manager's identity again.
Manager resumes USB after Android Auto stops without a cable replug on phones
that re-enumerate on reset. An old bridge host that predates the common lease
must be stopped before testing this transport.

The platform adapter supplies an established bidirectional byte stream. Stream
establishment direction is independent from protocol roles: the phone requests,
the head unit serves and approves. Future accepted-stream adapters use the same
contract. The iPhone adapter accepts a loopback app listener on port 17651;
the head unit connects over Apple USB mux v1/v2, then the phone sends HELLO
and requests exactly as below. The Apple adapter opens only ff/fe/02, selecting the lowest
configuration that has it when the current one has none, and only once the
driver asked for an iPhone; no reset, lockdown or OEM driver stop. A refused
connection (the phone app is closed) is asked again every 2 s on the same link.
See `docs/usb-phone-apple-access.md`.

Each record is a 12-byte header followed by at most 4096 payload bytes:

| Offset | Bytes | Value |
| --- | --- | --- |
| 0 | 4 | ASCII `NBU1` |
| 4 | 1 | Kind: HELLO=1, OPEN=2, DATA=3, END=4, RESET=5, ACK=6, HEARTBEAT=7 |
| 5 | 1 | Reserved, zero |
| 6 | 2 | Payload length, unsigned big endian, 0–4096 |
| 8 | 4 | Request ID, unsigned big endian; zero only for HELLO/HEARTBEAT |

Only DATA and HELLO may carry payload. The phone sends empty HELLO; the car
replies HELLO containing exactly `usb:<32 lowercase hex car-id>:worker` as ASCII,
without newline (from 0.37.0 the door too, while App Manager is closed: it
answers what it answers on Wi-Fi, `POST /v1/wake` included, which App Manager's
worker refuses with 404; it serves only a session whose first OPEN asks for a
window, and answers RESET to any other). This unsigned discovery value is not proof of car authenticity.
A saved USB car requires an exact identity match. HELLO precedes any OPEN. A new native app session can send HELLO again on the
same physical stream: this discards the previous logical request and invalidates
an unapproved proposal and old USB nonces, discards buffered old HTTP bytes, resets IDs and returns the same target. Example phone HELLO (hex):
`4e4255310100000000000000`.

OPEN begins one HTTP request; IDs strictly increase on this stream and must
never wrap or be reused. Request bytes are DATA carrying the existing HTTP/1.1
syntax, with the logical USB target as Host. After all bytes, the phone sends
END (half-close). The worker responds with DATA containing the complete HTTP
reply then END. Close of one HTTP request leaves the cable available. Both
senders wait for ACK after each DATA before sending another DATA; ACK means its
bounded payload has been consumed or forwarded, never approval of its content.
ACK carries the same request ID and no payload. At most one request runs at a
time. Split and coalesced records are valid; raw accessory reads always drain a
full USB transfer into a native buffer before parsing. Adapter writes are at
most 16 KiB, and framed writes at most 4108 bytes.

An early HTTP refusal may arrive before the phone finishes uploading: it stops
sending further body bytes and sends END. Already queued DATA is drained and
acknowledged, keeping the refusal and the next request usable. RESET cancels a
logical request. Android cancellation may instead close the physical stream;
this closes the worker-side request and discards incomplete staging. Detach
invalidates an unapproved USB pairing action. It preserves the remaining initial
pairing window and already approved transactions; reconnect queries results
instead of automatically retrying mutations. Invalid kinds, reserved bits,
lengths, IDs or lifecycle transitions close the stream. Before HELLO nothing is
served: the car side may have ended a session the phone still holds (App Manager
reopened, USB lent to an application), so well-formed records are passed over,
and OPEN is answered with RESET for its ID so that the phone starts over at once
instead of waiting for a reply. The phone sends an empty HEARTBEAT with ID zero every two seconds while its
foreground channel is held. Ten seconds without phone bytes closes the stream,
so a locked/background/dead app returns the car to unlock/reconnect guidance
even when closing Android's descriptor does not re-enumerate USB. The HTTP handler
retains its 15-second I/O idle and ten-minute total request deadlines.

USB signing uses the same method, route, nonce, body length and SHA-256 fields
but the domain `NBT-REQ-USB-1`. The trusted connection context selects this domain,
not the supplied Host header. Network listeners retain `NBT-REQ-1`. The nonce
reply body is `NBT-REQ-USB-1\n`; headers retain their existing contract. The exact
canonical fixture below ends with LF:

```text
NBT-REQ-USB-1
GET
/v1/apps
usb:0123456789abcdef0123456789abcdef:worker
0000000000000000000000000000000000000000000000000000000000000000
0
e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855
```

SHA-256 of those ASCII bytes: `59e1cdb9a7afb4acab4b209164d320ef3456fe839b1824f8c464bb1f8221b155`.
Signatures cannot be replayed across USB and Wi-Fi, or against a different target.
This adds no mutual car authentication or encryption.

Local `PHONE OPEN USB` enables/persists USB access and opens a five-minute wait
for cable, unlock and system accessory consent; USB opening does not require SESSION,
Wi-Fi credentials or a BSSID. It accepts pairing only on USB. A ready phone's
valid signed proposal starts the separate 60-second local approval deadline.
The reply is exactly `PAIR\tpending\tusb\n`. Local PHONE STATUS reports
`PHONE\tpair\t<immutable action-id>\t<phone name>\tusb`; iDrive shows No/Yes
without digits. No phone approval route exists. Only local Yes registers the
proposed key. Successful signed status is:

```text
STATUS	paired	Phone paired
USB	usb:0123456789abcdef0123456789abcdef:worker
```

Tabs above are literal. Existing Wi-Fi PAIR and CAR replies are unchanged.
`PHONE USB OFF` releases USB and persists its disabled state. Closing a pairing
window retains normal USB access while App Manager is open. Local PHONE STATUS
can report `PHONE\tusb-wait` only during an explicitly opened USB pairing
window without a ready channel. USB guidance stays on the USB pairing screen;
background USB availability never opens a main-menu dialog. Silence is recovery
guidance, not a measured lock diagnosis. USB initialization, retry and cleanup
run outside the Manager control loop. These commands never travel on the phone stream.

A phone keeps its selected Wi-Fi credentials/address or USB car identity plus
an optional saved alternate connection. Legacy records migrate to Wi-Fi. Switching
uses the existing signing key and a successful signed inventory read on the target
transport, without creating another pairing. The phone commits the preference
only after verification; failures and cancellation preserve the previous method.
The Manager continues serving both transports independently of that preference.
USB starts with App Manager; Release USB pauses it until Add Phone USB or reopening.
An absent/unready Wi-Fi interface does not prevent USB access.

For automatic application defaults, `state/manager/phone-usb-only` is an advisory,
private atomic file: `NBTUSBONLY1\n`, then at most four lowercase key ids with a
newline each. An initially USB-paired phone is listed until a verified Wi-Fi
inventory request succeeds. Legacy pairings count as Wi-Fi. Only current trusted
keys are counted; removed or stale entries cannot authorize anything. Unreadable
metadata omits the launch hint. NBTPHONE1 trust records stay unchanged for rollback.
Applications granted `wifi` receive `NBT_WIFI_PHONE_COUNT=0..4` at user launch,
counting pairings known to support Wi-Fi, without names or identifiers. The count
is a launch snapshot. Older managers omit it; applications retain their historical
default then. Listening availability never depends on this count.

### Application HUD output (bridge 1.25)

The host handles the optional native `hud` channel on descriptor 21 and
arbitrates the shared display. The installed bridge declaration carries the
capability. The review uses the existing send-car-commands permission.
See [HUD bridge](docs/hud-bridge.md) for message types, ownership and expiry.
