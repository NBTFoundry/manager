---
name: release-version
description: Choose the version number of a release - patch, minor or major - for NBT Manager, an nf-* application, the SDK, the installer, the toolchain or the phone app, from what changed since the last release. Use before every release tag, when writing its notes, and when the user asks what the next version should be.
---
<!-- SPDX-License-Identifier: MPL-2.0 -->
# Release version

[Semantic Versioning](https://semver.org): `X.Y.Z` tells a car owner, and
whatever builds on the release, what taking it costs.

| Part | Promise | The release holds |
| --- | --- | --- |
| Patch `Z` | The same, working better | Fixes only: bugs, crashes, speed, sound, wording, security. Nothing new to learn, nothing asked of the owner |
| Minor `Y` | More, and all that worked still works | Something new or visibly different: a feature, screen, setting, control, language; an interface others can use; a new requirement |
| Major `X` | Something that worked no longer does | A breaking change (table below) |

## Choose

1. **Read** what `main` holds since the last tag
   (`git log <last tag>..HEAD`), and what moved under each pin.
2. **The largest change decides.** One feature among ten fixes is a minor.
   The number names the content, not the reason for releasing: an urgent fix
   on top of an unreleased feature is still a minor.
3. **Raise one part by one, zero the parts to its right:** 0.5.8 gives
   0.5.9, 0.6.0 or 1.0.0. Each part stays below 1000 and the number never
   goes down: the car refuses a sequence that does not rise.
4. **Check against the notes** (skill `release-notes`): only `### Fixed` and
   `### Improved` is a patch; a `### New` is at least a minor; something
   taken away under `### Changed` is breaking. Number and notes that
   disagree: one of them is wrong.
5. **In doubt between two, take the higher.**
6. **Performance gate** (every release, user 2026-12-19): nothing may get
   slower unnoticed, menus included. Before the tag, on this machine, at
   the last release and at the new one (table below); a regression is
   fixed first, or named in the notes with its reason and the user told.
7. **Regression gate** (every release, user 2026-12-25: "breaking stuff to fix
   others or add features is a no go"): CI runs the last release's own tests
   against the new code and every release workflow waits for it; the manager
   also needs the recorded simulator check, an application its simulator sweep
   (`simulator/tools/app_sweep.py`) on every unit it has a package for. A test
   of the last release that fails is a regression to fix. Only a loss the user
   agreed to is named in `release/changed-tests.txt`
   (`<last tag> tests/<file>: <reason>`), and is said in the proposal.
8. **Say it** when proposing the release: the number and its reason, in one
   line. A major, and any 1.0.0, is the user's decision: stop and say what
   breaks. The better answer is usually to keep compatibility (migrate the
   data, keep the old capability) and release a minor.

## What counts

| Product (the number lives in) | Minor | Breaking |
| --- | --- | --- |
| NBT Manager (tag) | A feature on the car screen or a phone page; a bridge minor or capability; a phone route; a package or release field | An installed application stops running or is disabled (`NBT_BRIDGE_OLDEST_MINOR` raised, a capability removed or changed); a released phone app or installer no longer works with it; settings, applications or their files lost by updating; a new signing key |
| Application (tag) | A feature, setting or control; an upstream release with features an owner sees; a new permission; a newer NBT Manager needed | Saves, states, settings or files of the last release no longer read; a feature or a supported game format removed |
| SDK (tag) | A new API, capability or build variable | An application must change its sources or Makefile to build with it |
| Toolchain (`VERSION`, tag) | A new host, library or compiler release | The SDK must change more than its pin; what it builds no longer loads on a released manager |
| Installer (`Cargo.toml`, tag) | A feature or platform | A manager release or head unit it handled is refused |
| Phone app (`app.config.ts`, `package.json`, tag) | A screen or feature | A manager release it worked with is refused; an Android version dropped |

- **Pins:** a moved pin takes the level of what it changes here, not the
  level of the release it moves to. An SDK minor that only fixes an
  application's sound is a patch of that application; an installer that
  only takes the next manager release is a patch.
- **Applications** count their own versions, never upstream's (that one is
  in the package's information lines). `snes9x` 1.63.x and `doom` 1.0.x
  began on other numbers and carry on from them by these rules.
- **Phone app:** an update between store builds (`yarn ota`) keeps the
  number, which is part of the runtime. The next store build takes the
  level of everything since the last one and ships from a `vX.Y.Z` tag with
  store build number `X*1000000 + Y*1000 + Z` (distinct from local kit APK
  sequences).
- **Other numbers** have their own rules and do not follow `X.Y.Z`: the
  bridge version (skill `bridge-change`), the module ABI, Android version
  codes, test packages (`0.0.N`, sequence `N`, before the first release).

## Performance gate

| Product | Before the tag |
| --- | --- |
| SDK | `make perf` at the last tag and at `HEAD`: `ui-perf`'s budgets pass, time per move within ~20 % of the last tag's, the libretro menu test passes |
| Application | its SDK pin's `make perf` (above); a change of its own to the frame loop, video, sound or menus: the host build's time per frame on one fixed scene, last tag against `HEAD` (skill port-perf) |
| NBT Manager | its SDK pin's `make perf`, `make test` (redraw tests); GUI or loop changes: the frame pacer's `frame(s) slower than` lines on the desktop and in the car log, last tag against `HEAD` |
| Phone app, installer, toolchain | toolchain: an application's `make perf` and core time per frame built with both; others: start-up and the screens touched, by hand |

- Say the numbers in one line when proposing the release ("ui-perf list
  1.7 ms/move as 0.21.0; menu test passes").
- A release meant for a car test asks the user to watch the menus too:
  moving through a list, a grid, a dialog.
- Only the car gives absolute speed: these find regressions.

## While X is 0

- No major exists yet: a breaking change is a minor, with what breaks under
  `### Good to know`. A patch stays fixes only.
- The first release is 0.1.0.
- 1.0.0 is a promise, not a count: breaking changes need a major from then
  on. It is still published as a beta like every release; stable is set by
  hand later.

## Never

- Move, delete or reuse a released tag or number. A bad release is
  withdrawn (skill `app-catalog`) and fixed by the next patch, whose notes
  name the number skipped.
- Put a feature in a patch because it is small: new is new.
- Release a number with nothing for its reader: a release that only moves a
  pin still says what that gives.
