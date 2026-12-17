<!-- SPDX-License-Identifier: MPL-2.0 -->
# iDrive bridge

This PluginApp registers one `App Manager` menu entry, and three entries
**App shortcut 1-3** that open the application the manager assigns to each
(an application's settings page, **App shortcut**; `include/nbt/manager_settings.h`).
They carry fixed UUIDs (property 55), so iDrive stores them on favourite
buttons; changing an assignment never touches iDrive. Their focus ids are
32755 (App Manager) and 32756-32758: iDrive shows one entry per id, and
32752-32754 belong to other plugins (NBT-AAD's, another installer's). Their actions (102,
202, 302) are declared in the App Manager's pluginApp as well, as NBT-AAD's
favourite entry does. Every id in `NbtManager.xml` is unique, as in BMW's own
plugins: up to 0.16 actions 3 and 4 had the ids of the App Manager's text and
image models, and iDrive delivered no press (`tests/test_plugin_resources.py`). Their
names come from the plugin's text database, which iDrive reads when the head
unit starts: an entry bears the name of the application assigned to it
("android-auto" shows "Android Auto"), else "App shortcut <n>". Names change
only when the driver applies them: after an App shortcut change the list asks
"Restart head unit?"; Restart writes `manager/shortcut-names` and the text
database (SETUP NAMES), then restarts; Later writes nothing. The release
carries the database exactly as every release has (`make_resources.py`); the
one the manager writes has the same layout, byte for byte, and must pass
`pluginTextsValid` (read back, inflated, checksums) before it goes in
(`nbt/model/plugin_texts.hpp`, `tests/test_plugin_resources.py`). Only the
entries with an application assigned show: the plugin reads
`manager/shortcuts` each second and hides the others (RHMI property 3,
visible, on their entryButtons; they start shown, so they stay usable should
that fail). Each change opens a 60 s window on flash
(`state/manager/entries-guard`): iDrive stopping twice in a row with one open
turns hiding off for that plugin build (`plugin/entry_guard.hpp`). A press spawns the
launcher with `--shortcut<n>`; its worker brings a running application back
or writes `/dev/shmem/nbt-manager.shortcut` ("open", "start <app>"), and the
plugin then opens the manager as for its own entry (`plugin/shortcut.cpp`,
`src/worker/shortcut_dispatch.cpp`). The App Manager entry is the
only iDrive plugin NBT Manager needs: managed applications do not ship their
own. The manager's main menu starts them. OPTION opens the selected
application's settings, declared in its signed package. Holding OPTION stops it.
Applications that need more from iDrive (car data, the focus hold while they
are shown) are to get it through the bridge, the documented car interface
designed in `docs/app-bridge.md`, implemented by this plugin and the worker. Selecting it
spawns the fixed executable `/var/opt/nbt-manager/manager/nbt-manager-launcher`
with the sole argument `--open`, and holds iDrive's focus on an inert state while
the manager window is shown (see `docs/controller-input.md`, "iDrive focus
hold"). When a manager GUI is already running, selecting the entry brings its
window back instead of spawning. It starts the launcher as NBT-AAD starts its
daemon: QNX `spawn()` with a descriptor map, its own process group, default
signal actions, an empty signal mask, and NBT-AAD's `PATH` followed by the
HMI's environment without its `PATH` (`include/nbt/process/hmi_environment.hpp`).
No shell, no HMI descriptors, a non-zombie child. The launcher starts the
worker and then the GUI the same way (`src/process/child_spawn.cpp`), passing
its environment on and giving each one end of their private channel.
Failure to start is reported to QNX slog; success means the process was spawned,
not that a GUI opened. When `/var/opt/nbt-manager/manager/debug.log` exists
(checked at each selection), the plugin also appends its selections, focus
changes and hold actions to it (`src/log/log.cpp`, without rotation; see
`docs/bench-checklist.md`). The HMI process must be able to write that file.

Focus events (`triggerEvent`) are sent from the plugin's own `nbt focus`
thread (`focus_events.cpp`, `src/gui/focus_sender.cpp`), never from the
iDrive thread that runs its callbacks: iDrive answers them synchronously with
no timeout. When one is not answered within 3 s, the `nbt focus watch` thread
writes every HMI thread to the debug log (`hmi_threads.cpp`), again at 10 s,
and the plugin drops the hold, so iDrive can never be left frozen behind a
focus event.

When iDrive takes the blank state from the manager's window or from an
application holding iDrive, and neither the plugin (its release) nor BACK did
it, the debug log gets one line about 1.5 s later, once iDrive's new screen is
known (`focus_loss_poll.cpp`, `nbt/gui/focus_loss.hpp`): the cause (`car:`
reverse, a camera or a call; `driver key`, a native key the capture shim saw
up to 1.5 s before; else `unasked`, iDrive by itself), who held it and for how
long, iDrive's screen before and after (`hmi.graphicalContext`: state id,
layout, application type, title), the speed and the last key. One line per
10 s at most. The GUI's `iDrive signal pause|aside` line names what was on
its panel and for how long. The plugin reads nothing else of iDrive for it:
its moving-car lock for apps has no car data and is not read.

The launcher verifies a provisioned manager slot, supervises the GUI and worker,
and recovers an interrupted candidate trial. A managed lock prevents repeated
selections from opening another window while one is active. If the GUI dies, the
plugin's bounded liveness check releases the focus hold instead of waiting for a
stale lock. The preview shows worker startup status and closes after 45 seconds.
The desktop installer provisions the manager and stages manager updates.

`NbtManager.manifest` references the XML and generated image and text ZIPs.
`make qnx-plugin RHMI_LIBDIR=/path/to/libraries` produces the complete bundle in
`build/NbtManager/`. It needs local copies of `libAppFramework.A.so` and
`libCoreFramework.A.so` and the QNX 6.5 GNU C++ `_gpp` toolchain. Plugin-linked
code remains STL-free and performs no heap allocation. No BMW libraries are
distributed here. The menu icon and preview are generated by
`make_resources.py`.

The declarations, vtable layout and 0x200-byte storage are reconstructed ABI
assumptions informed by the existing AAD PluginApp and local framework
libraries. They match `libAppFramework.A.so` and BMW's own plugins in firmware
NBTevo_Y21432J (vtable slots, object size, `Runnable`, `pluginAppInfo`, delegate
layout; see `docs/head-unit-interfaces.md`), which is agreement with the
libraries, not runtime proof. The menu placement follows that reference. The
connector ID does not: each plugin has its own (firmware: ActiveSeating 17,
SecurityMenu 200; NBT-AAD 210). Sharing NBT-AAD's 210 makes the entry's focus
events do nothing and stops Android Auto, so the manifest uses 220. A
successful build is not proof that the plugin loads safely into `HmiMain3D`:
the bench checklist covers the ABI, placement, coexistence, action, process
launch, input and display clean-up. The desktop installer performs the initial plugin registration as
an explicit setup operation when the HMI filesystem is writable.


## iDrive's language

`car_language.cpp` subscribes to car data `vehicle.language`
(`{"language":<n>}`) when iDrive initialises the plugin and asks for it every
5 seconds until it answers, then once a minute in case changes are not
delivered. A new value is written to `/dev/shmem/nbt-manager.language`
(`src/gui/car_language.cpp`: a private record, as the wake records) and logged
as `iDrive language <n>`; the GUI reads it once a second for its Automatic
language (PROTOCOL.md, "Manager GUI controller"). The callback only parses a
short ASCII value and writes a few bytes. The numbers' meaning comes from
AAIdrive, which reads the same property through BMW's remote app interface;
reading it from this plugin, and the values, are car checks
(`docs/bench-checklist.md`, step 2). `kCarLanguage` switches it off. The menu
entry's own text, "App Manager", comes from the resource ZIPs
(`make_resources.py`) and is not translated.

## Phone wake and door

The plugin keeps a one-second idle poll as well as the active hold poll. After 15 seconds, and every
10 seconds while no door is live and the manager is closed, it asks the launcher for `--door`; a
shared-memory guard allows three failed starts and re-arms after 60 seconds of healthy door
liveness. A start refused only because the manager operation lock is busy (an open manager, the
automatic starts) gives its claim back: in 0.18.6 three such refusals right after boot left phones
without a door until the next boot. The launcher verifies and starts only the known-good slot's worker,
with a private readiness handshake, then releases its operation lock.

`phone_runtime.cpp` subscribes to `driving.speedActual` and
`hmi.graphicalContext`, and requests both once a second with the same delegates
because the subscription interval is a debounce limit. `framework.hpp` records
the three CDS add/get/remove ABI signatures, checked against the shipped
`libAppFramework.A.so` (SHA-256
`75aff211cfe29e904cdc8545bf8f4e9174c132dc0469e0a7ef84296391ada69f`).
Static inspection confirms the shared callback map and UTF-16 JSON value;
source freshness and runtime behavior remain car checks.

A signed wake creates a fixed private marker. Before opening (the manager's window over iDrive's
screen, no focus event: `nbt/gui/phone_show.hpp`), the plugin checks Open from phone (on
unless switched off), zero speed received within three seconds, a graphical
context that is no camera view (692, 1023, a `Camera` widget), neither reverse
gear nor park assist, and iDrive surface 256 the only one shown on the panel's layer (other
surfaces there must be hidden: Android Auto waiting in the background keeps its own; the log names
the shown one that blocks, or why the layer could not be read). The display query is asynchronous,
polled every 100 ms while it runs and bounded (3 s per LayerManagerControl answer), so it does not
block the HMI thread. Cameras and Android Auto return
busy; unknown/stale speed returns moving. The phone hears `open` once the
manager is shown, `busy` after 20 s without that. The car still owns every
approval.

Over iDrive's welcome screen, which iDrive keeps until a key (Bluetooth waits for it),
`hmi_key.cpp` asks the capture shim for one MENU press for iDrive (`nbt/capture/key.h`,
"A key for iDrive" in `docs/input-capture.md`).

Wake/liveness/boot-counter records use the existing QNX shared-memory behavior:
0600 owned regular objects with the opened inode checked against the name;
QNX's natural 2/3-link report is accepted only under /dev/shmem. Persistent
trust/settings/lifetime-lock files remain under the central managed-root path
policy and retain the one-link check. No fsync/rename is assumed on shmem.
The lifetime lock itself is on the managed QNX6 filesystem.

## RHMI speedlock bypass

Some regional NBT Evo builds (e.g. Australia, Taiwan) lock RHMI apps while the
vehicle is in motion via `CRhmiSpeedlockServer`. Under Settings › Maintenance ›
**App speedlock bypass** (off by default, behind a confirmation screen), the
manager writes `manager/speedlock-bypass`. From the existing 1 s `runnablePoll`
on iDrive's plugin dispatcher thread (no extra thread or timer),
`plugin/speedlock_bypass.cpp` reads that setting and toggles
`IRhmiSpeedlockService::setSpeedlockDisabled(bool)` live without restarting
iDrive (re-applying at boot only while on).

Before touching `HmiMain3D`, the plugin verifies:
- Both `/opt/hmi/ID5/lib/libhmiplugin.so` (full SHA-256) and
  `/opt/hmi/ID5/bin/HmiMain3D` (file size + first-64 KiB SHA-256) match an
  allowlisted build (`src/gui/speedlock_bypass.cpp`, currently `ID5_2211`).
- The cache's vtable (`_ZTVN9hmiplugin20CPluginInstanceCacheE`), its internal
  `COSMutex` vtable (`_ZTV8COSMutex`), and each TLS entry's vtable
  (`_ZTVN9hmiplugin23CPluginInstanceCacheTLSE`) match `dlsym`; the bucket walk
  holds `COSMutex::take/give` around `findSpeedlockService`, caps buckets at
  256 and chain hops at 64, and checks `dladdr` + Itanium RTTI
  (`20CRhmiSpeedlockServer` / `THmiPluginProxy<CRhmiSpeedlockServer,
  IRhmiSpeedlockService>`) on the service vtable and `vtable[4]`.
- A 15 s flash crash guard (`state/manager/speedlock-guard`,
  `plugin/speedlock_guard.cpp`): if iDrive stops while a window is open, the
  bypass is turned off for that plugin build so iDrive cannot boot-loop.

Status is recorded in `/dev/shmem/nbt-manager.speedlock` (read by
`manager.speedlock` in Self test) and one line is logged per state change.
