<!-- SPDX-License-Identifier: MPL-2.0 -->
# Self test

Settings › Maintenance › **Self test** checks, in about a minute, that NBT Manager and
what it gives applications work on this car: the manager's files, then a
small test application in each form (native program, module and guest, both
run by nbt-runner), started as any application is. Nearly everything is
automatic; the driver turns and pushes the controller once, taps and swipes
the screen when fitted, and answers two questions (the test screen, the
tone). It starts from the car's screen or from a paired phone (the phone
app's Self test panel, with App Manager open); with that panel open the
phone answers each test page while the test runs, wherever it was started,
with nothing to tap first.

## The bundled applications

The release carries them as named components (`docs/manager-release.md`),
each an ordinary signed package (`apps/selftest/`), signed with the
**manager key**, not the apps key:

| Component | Application | Form |
| --- | --- | --- |
| `selftest_native` | `manager-selftest-native` | native program |
| `selftest_guest` | `manager-selftest-guest` | guest |
| `selftest` | `manager-selftest` | module (the one the driver interacts with) |

- Application ids starting with `manager-` are the manager's: never from a
  phone, a session or provisioning; left out of `LIST`, the phone's lists,
  autostart and the slot check (`nbt_app_bundled`, `nbt/bundled.h`).
- Installed when a self test starts, from the running slot's
  `release.nbtr`, verified again against the manager key; signer `manager`
  in their profiles (`nbt/signers.h`). A newer release's components replace
  them at the next self test; an unchanged one is kept.
- A release without them reports "not in this release".
- Their screens are the SDK's UI kit (`sdk/docs/ui.md`) in the manager's
  theme and language: the colour bars, the prompt above them, the touch
  target over them. Texts in `apps/selftest/text/`; `make -f
  apps/selftest/selftest.mk text` writes `text.*` and `fonts/` (the tests
  fail while they are stale). The controller and the touches reach the
  probes as they came (`Window::observe()`), not as moves.

## The run (GUI, `src/gui/selftest_ui.cpp`)

1. Each application that runs is stopped first, as holding its row would
   (`STOP`, no fault counted): it would hold the screen. One that does not
   stop within 20 s is left, and its screen may fail the test.
2. `SELFTEST PREPARE` (worker's job): verifies the release, installs or
   keeps each bundled application, clears their fault guards and last
   reports. `SELFTEST\tready\t<app>,<app>,...` or `ERR selftest <reason>`.
3. "Next: colour bars and a rising tone. Then turn and push the controller;
   tap and swipe the screen if fitted" › Continue, then each application in
   turn with nothing to wait for, as `START` does (`OK screen`, the panel
   handed over, back when it ends or after 10 s without a frame). The screen
   asks the worker every 250 ms meanwhile (`kSelfTestPollMs`): the next one
   starts as soon as the manager's own surface is back on the panel. Each
   application ends as soon as its report is written; the native program and
   the guest show their colour bars 2 s, the module 4 s (its tone).
4. Two questions: the colour bars, the tone (Yes / No). The tone rises from
   400 to 1600 Hz in 3 s: a break or a skip in the sound is a click or a jump
   in it.
5. `SELFTEST REPORT <saw> <heard>` (`y`/`n`): the worker gathers its own
   checks, each application's report and the answers, keeps them in
   `state/manager/selftest.txt` and answers with the counts and what did
   not pass. `SELFTEST LAST`: the same for the kept report. A paired phone reads the
   kept report itself (`GET /v1/selftest`, worker and door), every check
   with its result and detail, and shares it.

## The application's report

`$NBT_DATA_DIR/selftest.txt`, written once (temporary file and rename) when
it ends; the worker reads at most 4 KiB, 24 lines:

```
SELFTEST1	<form>
<check>	<pass|fail|skip>	<detail>
```

`<check>` is `[a-z]{1,12}`, `<detail>` 0-40 printable ASCII. Checks:

| Check | Pass | Skip |
| --- | --- | --- |
| `bridge` | every declared capability granted, including the touch descriptor in all three forms | |
| `denied` | nothing granted that the package did not declare, and no diagnostics channel without `diag` | |
| `screen` | frames shown on the manager's surface while a line crosses the colour bars (detail: fps) | |
| `sound` | the audio output (mixer or device) opened | |
| `status` | the status line written | |
| `files` | its files folder listed | no files folder (hard disk) |
| `cardata` | a value of the speed or the outside temperature within 5 s | none (ignition off) |
| `policy` | a request outside the signed diagnostics policy (tester present to unit `5f`) refused by the manager (native program) | |
| `diag` | the engine computer answered a read (native program); the detail names the path, `gateway` or `MOST tunnel` | no gateway, no answer (on the MOST tunnel: asleep with the ignition off, or not reached), busy |
| `obd` | the engine computer answered OBD mode 01 (`01 00`, bridge 1.12; native program) | as `diag`, no answer, no route |
| `codes` | it answered a fault code read (`19 02 0D`: failed, pending or confirmed); the detail is their count (native program) | as `diag`, no answer, no route |
| `units` | at least one other unit of the policy (`13 18 19 29 10 40 60`) answered `22 F150`; the detail lists who did and who did not (native program) | none answered |
| `headunit` | the head unit (`63`) answered `22 F101` (its software and hardware parts; a negative answer passes too); the detail is the answer's size and path, the answer itself goes to the application's log (native program, bridge 1.20) | no answer, no route |
| `phone` | its phone page published (all three forms: a module's and a guest's through the runner); `published, the phone answered` once the phone app pressed the page's button | |
| `controller` | a turn and a push within 15 s each (module) | BACK pushed |
| `touch` | a screen tap within 15 s (module) | no touch in 15 s, BACK pushed |
| `swipe` | a drag to the right over a quarter of the screen within 15 s (module) | no touch, no swipe in 15 s, BACK pushed |

The native program asks the car eleven requests in a row, each waited for at
most 2 s, while its colour bars stay up ("Asking the car: n of m"); when the
engine computer does not answer, `obd` and `codes` are skipped and the other
units are still asked (car, 0.10.0: the body controller answered while the
engine computer did not). `units` tells whether the MOST tunnel reaches more
than the engine computer on this car (`engine-diagnostics.md`).

The phone page of each form carries a button, `selftest-answer`. The phone
app presses it (`POST /v1/companion/event`), which checks the way back from
the phone; a form that ran with no phone watching still passes with
`published`. NBT Manager has a phone page of its own for this, under the id
`manager` on the companion routes (PROTOCOL.md): a toggle that is on while a
test runs, a sequence that changes with each test, and the button
`selftest-start`. While its Self test panel is open the app reads that page
every three seconds and, for each new test, reads the three test pages every
second for at most five minutes. A manager without that page (before 0.12.0)
has the panel's "Take part in the test" instead, tapped before the run.

The page's button leaves a mark in RAM
(`/dev/shmem/nbt-manager.selftest-start`) that the screen takes within a
third of a second (`selfTestStartPoll`, `src/gui/selftest_ui.cpp`): from the
list, a settings page or a result it starts as its own Start does; during an
install, a pairing or with an application on the panel it waits five seconds,
then drops the request. The driver still presses Continue before the first
application and answers the two questions on the car.

The guest ends with exit status 125 once its report is written: 124 and
above is a crash to its host (`nbt/log/crash_report.hpp`), which writes a
crash report, with no signal and no core file. The worker removes the bundled
applications' crash reports in `SELFTEST PREPARE` and adds `crash` when it
gathers the report: the guest's must be there (`report <n> written`); a
report of another form, or one with another ending, fails with how it ended.
A phone's list never has these reports (hidden ids).

The diagnostics channel is a descriptor of the application's own process:
the SDK has it for a native program only, so that form declares and checks it
(0.5.1 had the module check it: `diag not granted` failed on every car). The
phone page is the process's too, and the runner passes it on for a module or
guest since bridge 1.11, so all three check it.

A missing report is `start fail` ("no report"). The worker adds
`manager.release` (verified, version), `manager.runner`, `manager.files`
(the hard disk's files root), `manager.space` (free space), `manager.audio`,
`manager.plugin`, `manager.shim`, on the original NBT `manager.screen`,
`unit.firmware`, `unit.wifi` and the answers `you.screen`, `you.sound`.

`manager.screen` (original NBT only, `original-nbt.md`, "Car screen"): `car
screen in use` passes; `failed: <reason>` fails (this version stays headless
until `--display-retry` or another version); `turned off` (`--display-disable`)
is skipped.

`unit.firmware` is the head unit's build (`head-unit-builds.md`): a build of
the manager's own unit passes (NBT Evo; the original NBT for the x86 manager),
another or an unknown one fails, none readable is skipped. `unit.wifi` passes when the unit has Wi-Fi Direct (the detail says
whether it has CarPlay too) and is skipped when it has none: the phone cannot
join that car's Wi-Fi.

`manager.plugin` is what the installer asks the launcher on Connect
(`--plugin-status`, `install-flow.md`): `loaded` passes. This GUI was started
by the plugin, so `not-coded` or `pending-restart` here is a warning the
installer would give wrongly on this car: it fails.

`manager.shim` is the capture shim in this start of iDrive
(`hmi-restart.md`): `loaded` passes; `not in this start; armed for the next`
and `off after failed starts` fail (without it iDrive gets the controller's
keys and takes the screen for media sound); `turned off` and `not installed`
are skipped, `not on this unit` too (the original NBT: no shim, and its release
carries no test applications: their rows are `not in this release`).

`manager.audio` is how the sound went while the three played, from the
audio mixer's state file (`audio-mixer.md`): `media, level L, G gaps, Q
grown`: the native audio setting the mixer plays through (`media` or
`interrupt`), the output's level now and what was counted since `SELFTEST
PREPARE`. Run the test once with each setting to check both inputs. It fails when the output played a gap. A queue made longer is the
mixer settling on this car (a client ran dry three times and got more room):
shown, and passed. It is skipped when no mixer has run (`no mixer`).

## Reply

`SELFTEST\t<passed>\t<failed>\t<skipped>`, then for each check that did not
pass, at most 16, `\t<group>.<check>|<f|s>|<detail>` (groups `manager`,
`unit`, `native`, `guest`, `module`, `you`). The GUI names groups and checks in the
car's language; details stay as written.
