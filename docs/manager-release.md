<!-- SPDX-License-Identifier: MPL-2.0 -->
# Manager release format

Manager releases use a key reserved for the manager, separate from managed
application keys. The signing workstation retains the private key; the trusted
public key is provisioned independently. This format and verifier do not install
or activate a release.

`NBTRLS1` contains a 16-byte header, an exact-byte ASCII manifest, a 384-byte
RSA-3072/SHA-256 PKCS#1 v1.5 signature over the header and manifest, then eight
raw component payloads in fixed order. The header is `NBTRLS1\n`, followed by
big-endian 32-bit manifest length and signature length. The manifest fields are
ordered `version`, `sequence`, `platform`, `compat`, optional `bridge` lines
(see below), followed by a `_size` and
`_sha256` field for each of: `launcher`, `gui`, `worker`, `plugin_lib`,
`plugin_manifest`, `plugin_xml`, `plugin_text`, `plugin_images`. Each field is
`name=value\n`; duplicate, extra, malformed and out-of-order fields are rejected.
`platform` is the head unit's: `qnx6.5-armv7le` (NBT EVO), `qnx6.5-x86` (the
NBT, `docs/original-nbt.md`) or `linux3.12-armv7hf` (EntryNav2,
`docs/entrynav2.md`); a manager takes only its own, with its
CPU's ELF programs (`package_release.py --platform`).

`NBTRLS2` keeps that exact header, signature, bounds and eight components and
appends a ninth component, `capture_lib` (an ARMv7 ELF shared object `ET_DYN`
for the early-boot DSI preload shim).

`NBTRLS3` keeps the same header, signature, bounds and eight fixed components,
then up to eight **named components**, each a `<name>_size` and `<name>_sha256`
pair in the manifest, in payload order. A name is `[a-z][a-z0-9_]{0,23}`,
unique, and never one of the fixed roles. The verifier knows two names:
`capture_lib` (ARM `ET_DYN`, as in `NBTRLS2`) and `runner` (`nbt-runner`, an
ARM ELF program that runs applications built without the QNX SDP). Any other
name is checked by size and digest only, so a later release can add a
component that an `NBTRLS3` launcher stages without knowing it: the slot keeps
the whole release (`release.nbtr`), and the new release's own code reads the
component from it. Staging copies `runner` next to the GUI and the worker
(`manager/slots/<n>/runner`, mode 0700), and the slot check covers it.
`tools/package_release.py --component runner=<path>` writes `NBTRLS3`.
Releases also carry `selftest_native`, `selftest_guest` and `selftest`: the
self test's applications, signed with the manager key (a package, and two
patches of it), which the worker reads from the slot's `release.nbtr` ([self-test.md](self-test.md);
`tools/bundled_apps.py` signs them for `build_release.py` and CI).

`NBTRLS4` is `NBTRLS3` with every component compressed, each its own zstd
frame (window at most 8 MiB):

- After the `bridge` lines: `stored_sha256`, the SHA-256 of the whole payload
  section as stored (every frame, in order).
- Per component: `<name>_size` and `<name>_sha256` (unpacked), then
  `<name>_stored_size` (its frame).
- Verification hashes the stored bytes and checks `stored_sha256` before
  decompressing anything, then decodes only the ELF components' heads for the
  ELF check. Staging decodes each component once and checks its unpacked
  digest.
- `tools/package_release.py --compress zstd` writes it; the default stays
  uncompressed until the managers in cars read it (see below).
- A newer format (`NBTRLS5` to `NBTRLS9`) is refused with "this release needs
  a newer NBT Manager".

All four formats share the same manager signing key and strict verification
rules. `nbt-manager-launcher --capabilities` prints
`formats=NBTRLS1,NBTRLS2,NBTRLS3,NBTRLS4`. The installers do not ask it: their Update
stages a release with that release's own launcher (docs/install-flow.md), so a
new format needs no older-format release first and kits carry one release.
From the phone's manager page (the worker), the stable launcher stages the
upload at the next opening, so a launcher that does not list the release's
format refuses it: `update NBT Manager once with the installer first`.
`NBTRLS3` was made extensible so that it is the last uncompressed format.

**Rolling out `NBTRLS4`.** A car's stable launcher stages phone updates, so
the first release that reads `NBTRLS4` ships as `NBTRLS3`. Later releases may
be `NBTRLS4`. The phone and the installer pick the newest release the car can
read (`/v1/manager` formats) before the latest, and the catalog lists each
release file's `format`.

Published releases are `NBTRLS3` still, and stay so while patches are made of them: a
patch (PROTOCOL.md "Patch updates") gives the release file byte for byte from the
installed one, which compressed components would leave nothing in common with.

Each optional `bridge=<major>.<minor>|<capabilities>` line declares one served
major, in increasing major order, at most two. Canonical version components
are bounded to 16 bits (major is nonzero); comma-separated capability names
are unique, 1-24 lowercase letter/digit/hyphen characters starting with a
letter, at most 255 bytes per list. An empty list uses a trailing `|`.
`tools/package_release.py` defaults to `tools/bridge.py`'s `CURRENT`,
`bridge=1.7|show,status,live-settings,most,gamepad,controller,files,hold,car-data,net,runner`. The lines
cannot state the oldest minor the worker runs (1.5): the worker carries it
(docs/app-bridge.md, "Versioning and dependencies").
Repeated `--bridge '1.0|...'` overrides describe the actual built worker;
`--no-bridge`, or a legacy release without lines, serves no bridge. The C and
Rust verifiers validate these signed fields independently.

Staging checks every installed application's recorded requirements before
changing the inactive slot, under the manager operation lock and all app
transaction locks. An update that drops a required version/capability is not
refused: it disables that application until it is updated (PROTOCOL.md,
"Disabled until updated") and writes `Disabled until updated: <app>: <reason>`
to stderr; explicit older-release recovery writes `Recovery warning: <app>:
<reason>`. Busy or
invalid application records still stop staging. Pending/trial activation blocks
new application provisioning/updates so its dependency snapshot stays valid.
Provisioning reads the active authenticated release's provider, keeping this
check independent of the stable launcher's own age.

Initial setup installs the launcher that understands this contract.
Ordinary manager updates replace only GUI and worker. See
[the bridge contract](app-bridge.md) for application records.

Each nonempty component is at most 64 MiB and the combined payload is at most
128 MiB, unpacked and as stored. The first four components must be QNX-compatible 32-bit little-endian
ARM ELF; the plugin library must be a shared object. This ELF check establishes
architecture and object type only, not runtime ABI compatibility. The verifier
checks all lengths, the signature, every payload digest and exact end of file.
Component identifiers are fixed roles, not paths or installation instructions.
The component-copy API rechecks the digest while copying into a caller-supplied
new empty file. The caller must obtain that file through the path policy and
remove a partial output after any failure; the copy API does not activate files.

Build the QNX binaries and plugin bundle, then package with an external private
key:

```sh
python3 tools/package_release.py --version v1 --sequence 1 --compat demo-1 \
  --key manager-private.pem --launcher build/nbt-manager-launcher \
  --gui build/nbt-manager-gui --worker build/nbt-managerd-qnx \
  --plugin-dir build/NbtManager --output manager-v1.nbtr
build/nbt-verify-release manager-v1.nbtr manager-public.pem demo-1
```

**Gates.** A release is signed only when all pass; no switch turns them off, and each has its
own test in `tests/test_release_gates.py`:

1. `ci.yml`, on every push and again from `release.yml`: all tests, the tests of the last
   release against the new code (the SDK's `tools/previous_tests.py`), and all tests under ASan
   and UBSan. A test that fails once must pass five times in a row by itself, and the run then
   names it as unstable: it is a race in the test or in the manager. On a push that is a
   warning, listed at the end of the run with every skipped test. Before a release
   (`NBT_RELEASE_TESTS=1`, `tools/run_tests.py --release`) an unstable test fails the run, and so
   does a skipped one that `release/allowed-skips.txt` does not name with its reason: fix it,
   then tag.
2. Tests stay (`tools/check_tests_kept.py`, on every push): a test of the last release that is
   gone or renamed, its file too, fails, unless `release/changed-tests.txt` names it,
   `<last tag> tests/<file>::<test>: <reason>`. The same line lets one test of the last release
   fail against the new code: it is left out there, the rest of its file runs. One test a
   line; whole files are no longer taken (the six lines up to v0.56.1 remain).
3. The simulator, on all three units, on a maintainer's machine (it needs BMW's files):
   `nbt-sim release-check --record` in the simulator writes `release/simulator-check.txt` after a
   full pass, with a digest of everything a release is built from, the simulator's commit and the
   digest of its known problems (`tools/simulator_check.py`). Commit it before the tag.
   `verify` refuses: a source that changed since; a missing step (`STEPS` in the tool, twelve);
   a simulator commit that is not on its public main branch with those known problems; a step
   of NBT EVO that failed and passed when done again (`again=`), unless
   `release/simulator-retries.txt` names it for these sources with the reason the failure is
   not the manager's.

Before the tag, a dry run of the whole release on `main`
(`gh workflow run release.yml --ref main -f version=X.Y.Z`): a step that fails once the tag is
pushed costs a version (v0.60.10).

`main`'s pushes also build both QNX units in the private image (`build-qnx.yml`, the release's own
job): a toolchain file the image lacks (`ci/qnx/README.md`) shows there. And `ci.yml` compares the
SDK's copies of the bridge's readers with their sources here: a warning on a push, a failure before
a release.

Not a release gate, on every push to `main` (`tools/check_fix_tests.py`): a commit that changes
`src/` or `plugin/` changes `tests/` too, or ends its message with `No-test: <reason>`. Before
pushing: `python3 tools/check_fix_tests.py origin/main HEAD`. The commit's new and changed tests also
run on the code before it, and one at least must fail there (`tools/fix_proof.py origin/main HEAD`, a
minute a commit), or the message ends with `No-proof: <reason>`.

What a driver relies on, and its tests: `docs/kept-behaviour.md`.

**CI releases.** Pushing a tag `vX.Y.Z` (each part below 1000) runs
`.github/workflows/release.yml` and publishes one release per head unit
(`nbt-manager-X.Y.Z.nbtr` for NBT EVO, `-x86.nbtr` for the NBT, `-entrynav2.nbtr`), the manager
public key and `SHA256SUMS` as a GitHub release (a pre-release while X is 0). The
release sequence is `X*1000000 + Y*1000 + Z`, so every later tag updates an earlier
release; a local kit (sequence from its keys directory) cannot replace a CI release
until its sequence is higher. The worker carries `release/apps-public.pem`.

Each release has notes for car owners, `release/notes/X.Y.Z.md`
(`release/notes/README.md`): the build refuses a tag without them, and the
publishing job puts them at the top of the GitHub release. An application's
notes are the same file in its own repository, next to `package.args`.

Four jobs split what each one can reach. The build runs in the private QNX image
(`ci/qnx/README.md`) with no secret. The sign job runs in the `release` environment,
which hands out `MANAGER_SIGNING_KEY` only to `v*` tags and only after a maintainer
approves the run; it executes nothing but `tools/` from the tag, `zstd` and
`openssl`, never a build output, writes the key outside the workspace for that one
step and refuses a key that is not the pair of `release/manager-public.pem`. A
separate job runs the build's verifier on the signed file without any credential,
and the publishing job, the only one with write access, executes nothing from the
build. All actions are pinned to commit SHAs. The build also checks out
`NBTFoundry/sdk` at the commit `sdk.ref` names and builds `nbt-runner` from it
(`make qnx-runner`, the `runner` component).

Application packages (`.nbt`) are released the same way by
`.github/workflows/app-release.yml`, which application repositories call from their
own `v*` tag workflow with the SDK commit, build command and executable. The
package description is the repository's `release/package.args` (`tools/package.py
@FILE`, also used by its Makefile); the sequence follows the same rule. The apps key
is the secret `APPS_SIGNING_KEY` of the application repository's `release`
environment and must be the pair of `release/apps-public.pem` here (a developer's
repository passes `public-key`, its own public key file, and signs with its own
key: PROTOCOL.md, "Developer keys"); signing is the `sign-package` action
(`.github/actions/sign-package`), which a repository can also call on its own; the sign job
takes `tools/package.py` from the called workflow's own commit, and the verify job
checks the package with `nbt-verify` built from that commit. By default the build
runs on a plain runner with the SDK's own toolchain and never touches the private
image; only a build that needs the QNX SDP passes `qnx: true` (none does today).
One whose build embeds Git LFS files (Doom's shareware data) passes `lfs: true`.
`assets` names a folder of files to install next to the executable, taken after
each unit's build. The build ran the application's code, so `tools/check_assets.py`
of the workflow's own commit reads and checks the whole archive (PROTOCOL.md,
"Assets") before it writes a file of it: in the `assets` job, which also tries the
package with a throwaway key and runs with `publish: false` too, and in the sign job.
Every application release is published as a pre-release (a beta), whatever its
version; a maintainer marks it stable by hand later, on its GitHub release page. A
caller passes `prerelease: false` only to publish a stable release at once.

**Patches.** Both workflows also publish what changed since earlier versions alone
(PROTOCOL.md, "Patch updates"), made and tried by `tools/release_patches.py`: one
`<file>-from-<version>.nbtd` per head unit for each of the ten newest stable and twenty
newest beta releases before it, so a car goes from any of them to the new version in one
step, and for NBT Manager `<file>-whole.nbtd`, the whole release compressed, for a car with
any other version. One above 60 % of the full file is left out; the full files are always
there. The sign job fetches the earlier releases before it holds the key and refuses one
without the right signature; the verify job applies every patch with the car's own code
(`nbt-apply-patch`) to the published file it is from, and nothing is published unless each
gives the new file byte for byte. NBT Manager's start after 0.58.1, the last version that
takes none; a dry run makes them from older ones, to try the whole path.

Both workflows end by starting the rebuild of the application catalog
(<https://nbtfoundry.github.io/catalog.json>, which the phone app, the desktop installer and the site read):
the `update-catalog` action (`.github/actions/update-catalog`) runs the `pages`
workflow of `NBTFoundry/NBTFoundry.github.io`, so a release is listed a minute or
two after it is published. It signs in as a GitHub App of the organization,
installed on that repository alone with the Actions permission
(`CATALOG_APP_CLIENT_ID` and `CATALOG_APP_KEY`, secrets of each repository's
`catalog` environment); a repository without them waits for the catalog's own
schedule. `.github/workflows/catalog.yml` does the same when a manager release is
changed by hand (marked stable, deleted).

The desktop installer and target launcher enforce the manager signing key,
release sequence, installation and rollback policies described below. A valid
signature alone does not establish hardware compatibility.

```mermaid
stateDiagram-v2
  direction LR
  [*] --> Stable: initial setup, first slot verified
  Stable --> Pending: release staged in the inactive slot
  Pending --> Pending: a newer release replaces an unconfirmed candidate
  Pending --> Trial: next launch records a trial
  Trial --> Confirmed: 5 s of healthy GUI, its worker answering
  Trial --> Stable: failure or interrupted trial, rolled back
  Confirmed --> Stable: candidate becomes the stable slot
```

A normal update stages a higher sequence; recovery stages an older release
without lowering the high-water mark. Once confirmed, the candidate's slot is
the stable one and the high-water mark rises to its sequence.

The manager state module provides bounded, path-free activation records and
in-memory transitions for a stable slot and a pending candidate. Normal updates
increase the high-water mark only after a supervised process proves healthy;
explicit recovery may select an older release without lowering that mark.
Rollback restores the previous slot and digest. Callers must verify each slot's
release against the independently provisioned manager key and match its digest
and sequence to the record. The store writes records under `state/manager`
through the path policy, serializes changes and discards an interrupted temporary
record only when a valid committed record exists. If the first record is
interrupted before commit, setup retries it only after re-verifying the complete
initial slot against the signed release.

The staging core expects a separately provisioned `trust/manager.pem` public key,
`trust/manager.conf` containing `NBTMANAGERPROFILE1\ncompat=<token>\n`, private
`manager/slots/0` and `manager/slots/1` directories, and a release uploaded to
`state/manager/release.upload`. These paths are fixed by the path policy. It
verifies the uploaded release, verifies the current signed slot and its GUI and
worker before touching the inactive slot, and re-verifies the staged bytes
before recording a pending update. It refuses to stage while the GUI lock is
held. The launcher verifies the signed slots, records a trial before launch and
confirms it after 10 seconds of healthy GUI and worker operation. A GUI that
ends with status 0 during a trial (closed, or ended before it was ready) ends the session
without a crash report or restart.
An interrupted trial is rolled back on the next launch, and staging a newer
release drops a candidate that never confirmed (staged but never opened, or a trial cut short)
for the known-good slot first, as that launch would. The launcher and staging core serialize
through the manager operation lock. Initial setup retries interrupted first
installation after verifying its signed release and existing slot contents.

The signed release also contains the launcher and plugin. Updates stage only
the GUI and worker, so release publishers must keep them compatible with the
installed launcher for the trial. Once a release is confirmed, the running
manager replaces the stable launcher and the iDrive plugin with the release's
own and asks the driver to restart iDrive when the plugin changed (`SETUP`,
PROTOCOL.md "The manager's own installation"). A paired phone can send a
release; once the driver approves it, the GUI ends and the launcher stages it
and starts it at once, keeping iDrive held on the manager (PROTOCOL.md "Manager
updates from a phone").

The provisioned launcher accepts `--stage-update SIZE SHA256` with the signed
release on standard input. It requires exact length and EOF, applies idle and
overall deadlines, verifies the manager signature and declared digest before
replacing its private upload, and binds staging to that same digest. Success
prints `PENDING`; the candidate is confirmed only after a subsequent successful
supervised launch. `--stage-recovery` uses the explicit older-release policy.

Initial enrollment has a host-tested target transaction that verifies the
release and manager key before provisioning the private manager layout. It
publishes the key, profile and launcher through fixed temporary files and
stages the first signed slot. Retrying accepts matching completed files and
refuses conflicts; interrupted slot writes restart from the verified release.
The desktop installer invokes this transaction and HMI registration over SSH.

The launcher also provides a first-install stream receiver. It
requires exact declared lengths and EOF, checks the release signature and
expected digest, checks the target and storage, and only then creates the
managed root. It preflights the HMI layout and registers the plugin after
manager enrollment. The desktop application supplies the signed launcher and
release over SSH.

The initial HMI registration transaction publishes the five signed plugin
components to a dedicated `Plugins/NbtManager` directory. It checks the HMI
root and filesystem, preserves existing plugins, rejects extra or unsafe
entries and can retry its private staging directory after interruption. It
requires the HMI filesystem to be writable.

The target checks QNX 6.5 and its ARMv7 CPU flag before enrollment. QNX
[documents the ARMv7 flag](https://www.qnx.com/developers/docs/6.5.0SP1/neutrino/technotes/QNX_for_ARMv7_Cortex_Processors.html)
and [requires a write-capable descriptor for `fsync`](https://www.qnx.com/developers/docs/6.5.0SP1.update/com.qnx.doc.neutrino_lib_ref/f/fsync.html).
