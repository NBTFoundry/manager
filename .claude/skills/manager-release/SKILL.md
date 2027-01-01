---
name: manager-release
description: Publish a signed NBT Manager release (.nbtr) from a vX.Y.Z tag through CI, and move the application repositories' pins to the manager's release workflow when it changed. Use only when the user asks for a manager release.
---
<!-- SPDX-License-Identifier: MPL-2.0 -->
# Manager release

Process: `docs/manager-release.md` ("CI releases"), `.github/workflows/release.yml`.
Only when the user asks.

0. **Gates** (docs/manager-release.md, "Gates"; the workflow refuses without them):
   `ci` green on `main`, and `nbt-sim release-check --record` passed on all
   three units, its `release/simulator-check.txt` committed last (any later
   source change needs a new check). Read every line of
   `release/changed-tests.txt` for the last tag to the user in the proposal:
   each is something that worked and no longer does. A failure is a
   regression to fix, never a test to edit. Each of these fails the run:
   - **An unstable or skipped test** (`UNSTABLE:`, `SKIPPED:` at the end of
     `main`'s CI): fix it before the tag. `release/allowed-skips.txt` is for
     a test CI cannot run, with the user's agreement.
   - **A test gone or renamed** since the last tag without its line
     (`python3 tools/check_tests_kept.py`): `<tag> tests/<file>::<test>:
     <reason>`, one test a line, never a whole file.
   - **A simulator step done again** (`--again`): on NBT EVO it is the
     manager's failure until shown otherwise. Fix and run a new check; only
     with the user's agreement, a line in `release/simulator-retries.txt`.
     Never write `simulator-check.txt` by hand. `python3
     tools/simulator_check.py verify --simulator ../simulator` before the
     tag; the simulator's commit must be pushed.
   - **Fixes are batched** (user, 1 Jan 2027): never one release per fix. Collect what is
     ready and what waits for a decision, propose one release with its list; a single
     urgent fix goes alone only with the user's word.
   - **Every commit on `main`** that changes `src/` or `plugin/` brings its
     test, or ends with `No-test: <reason>` (`tools/check_fix_tests.py`); that test fails on
     the code before it, or `No-proof: <reason>` (`tools/fix_proof.py origin/main HEAD`).
1. **Ready:** `main` holds what ships, its CI is green, and locally
   `nice make -j"$(nproc)" pre-commit test` and, with the QNX environment,
   `make qnx-check stack-report` pass. These use the SDK at `../sdk`, CI the
   commit in `sdk.ref`: `../sdk` must be checked out at `sdk.ref`, or
   `sdk.ref` moves to the SDK commit the kits were built and car-tested with
   (v0.3.0 failed in CI on a stale `sdk.ref`). A car-facing change not yet
   tried in the car: say so (a kit first: manager-kit).
   Packaging code changed: exercise the signing steps with a temporary test
   key and exactly their sparse-checkout files before tagging. Check both
   `release.yml` and `app-release.yml`: imports such as `tools/presentation.py`
   must be present in signing, and app PNGs must come from the pinned source's
   `release/` directory. Validate build and signing independently.
2. **Version** `vX.Y.Z`: patch, minor or major by skill `release-version`,
   said to the user with its reason. Each part below 1000; the sequence
   `X*1000000+Y*1000+Z` must be above the last release's
   (`gh release list -R NBTFoundry/manager`). It is published as a pre-release
   (beta), whatever X; stable is set by hand later.
3. **Notes:** `release/notes/X.Y.Z.md`, committed and pushed before the tag
   (skill `release-notes`). The build fails without it.
   Then the dry run, green before the tag: `gh workflow run release.yml
   --ref main -f version=X.Y.Z` builds both QNX units in the private image,
   which CI on `main` does not. A missing toolchain file: `ci/qnx/README.md`.
4. **Tag and push** on `main`: `git tag -s vX.Y.Z -m "<summary>"`,
   `git push origin vX.Y.Z`. Pushed tags stay unchanged, including builds that
   fail before publication; a fix on another commit takes a fresh version.
5. **Approval:** the sign job waits on the `release` environment. Apply
   existing session authorization when it explicitly covers approving the
   signing gate; otherwise the user approves under "Review deployments".
   Follow the run through signing, verification and publication.
6. **Check** the published `nbt-manager-X.Y.Z.nbtr`, the public key and
   `SHA256SUMS`: download them and run
   `build/nbt-verify-release <file> release/manager-public.pem nbt-evo-dev`.
   The run's `catalog` job starts the catalog's rebuild
   (`.github/actions/update-catalog`), as does marking the release stable
   (`catalog.yml`): `curl -s https://nbtfoundry.github.io/catalog.json` lists
   it after the Pages rebuild. If `catalog` fails, inspect its logs and the
   Pages run separately: the release itself may already be published.
7. **Applications:** each nf-* `release.yml` pins
   `app-release.yml@<manager commit>`. When the workflow, build image,
   packaging helpers or verifier changed since that commit, update the
   affected pins after the Manager release has passed signing and verification.
   Check nf-* plus template, examples and community-apps (both check and release
   workflows); commit each repository separately. Finish this dependency check
   before starting application release tags.
8. **Installer:** nothing. Desktop installers (0.5.0 and later) carry no
   manager release: they download the newest stable one from the catalog at start (0.17.0
   and later; betas with Beta releases ticked, the default before).
9. **Report:** the release URL, its sequence, what changed for cars.
