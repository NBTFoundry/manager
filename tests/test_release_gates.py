# SPDX-License-Identifier: MPL-2.0
"""Nothing is signed without the tests and the simulator (docs/manager-release.md, "Gates"), and
what a driver relies on keeps its test (docs/kept-behaviour.md)."""
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
REPORT = """# Release check

- NBT EVO: NBT Manager 1.2.3 (`a.nbtr`)
- NBT: NBT Manager 1.2.3 (`b.nbtr`)
- EntryNav2: NBT Manager 1.2.3 (`c.nbtr`)
- Simulator: COMMIT, known problems KNOWN

| Step | Result | Minutes | Summary |
| --- | --- | --- | --- |
""" + "".join(f"| {step} | pass | 1.0 | ok |\n" for step in (
    "evo-gate", "evo-sweep", "evo-apps", "evo-update", "evo-guard", "nbt-gate", "nbt-idrive", "nbt-sweep",
    "nbt-update", "entrynav2-gate", "entrynav2-sweep", "entrynav2-apps", "entrynav2-update")) + "\nPASSED\n"
OK = "simulator_check: OK, these sources passed on NBT EVO, NBT, EntryNav2"
UNLOOKED = " (the simulator's commit was not looked up: --simulator)\n"


def clean(**changed):
    """The environment without what a release's own run sets: these tests say it themselves."""
    env = {name: value for name, value in os.environ.items()
           if name not in ("NBT_RELEASE_TESTS", "NBT_PREVIOUS_TESTS", "GITHUB_STEP_SUMMARY", "GITHUB_ACTIONS")}
    return dict(env, **changed)


def git(root, *args):
    return subprocess.run(["git", "-C", root, "-c", "user.name=t", "-c", "user.email=t@example.org",
                           "-c", "commit.gpgsign=false", *args], check=True, capture_output=True, text=True).stdout


class SimulatorRecord(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name) / "manager"
        for name in ("tools", "src", "docs", "release/notes"):
            (self.root / name).mkdir(parents=True)
        shutil.copy2(ROOT / "tools/simulator_check.py", self.root / "tools")
        (self.root / "src/a.cpp").write_text("one\n")
        (self.root / "sdk.ref").write_text("0" * 40 + "\n")
        git(self.root, "init", "-q", "-b", "main")
        self.commit()
        # The simulator, with the known problems the check ran with.
        self.simulator = Path(folder.name) / "simulator"
        (self.simulator / "host/nbtsim").mkdir(parents=True)
        (self.simulator / "host/nbtsim/known-problems.json").write_text("[]\n")
        git(self.simulator, "init", "-q", "-b", "main")
        self.commit(self.simulator)
        self.known = hashlib.sha256(b"[]\n").hexdigest()
        self.report = Path(folder.name) / "report.md"
        self.write()

    def write(self, change=lambda text: text, commit=None, known=None):
        commit = commit or git(self.simulator, "rev-parse", "HEAD").strip()
        self.report.write_text(change(REPORT).replace("COMMIT", commit).replace("KNOWN", known or self.known))

    def commit(self, root=None):
        git(root or self.root, "add", "-A")
        git(root or self.root, "commit", "-q", "--allow-empty", "-m", "change")

    def tool(self, *args):
        done = subprocess.run([sys.executable, self.root / "tools/simulator_check.py", *args],
                              capture_output=True, text=True, check=False)
        return done.returncode, done.stdout + done.stderr

    def recorded(self):
        self.assertEqual(self.tool("record", self.report)[0], 0)
        self.commit()
        return self.tool("verify", "--simulator", self.simulator)

    def rewrite(self, change):
        record = self.root / "release/simulator-check.txt"
        record.write_text(change(record.read_text()))
        self.commit()

    def test_only_the_checked_sources_are_released(self):
        self.assertEqual(self.tool("verify")[0], 1)  # never checked
        self.assertEqual(self.recorded(), (0, OK + "\n"))
        self.assertEqual(self.tool("verify"), (0, OK + UNLOOKED))
        (self.root / "docs/a.md").write_text("words\n")
        (self.root / "release/notes/1.2.3.md").write_text("words\n")
        (self.root / "release/simulator-retries.txt").write_text("# none\n")
        self.commit()
        self.assertEqual(self.tool("verify")[0], 0)
        for name in ("src/a.cpp", "sdk.ref"):
            before = (self.root / name).read_text()
            (self.root / name).write_text("two\n")
            self.commit()
            status, output = self.tool("verify")
            self.assertEqual(status, 1, name)
            self.assertIn("the sources changed", output)
            (self.root / name).write_text(before)
            self.commit()
        self.assertEqual(self.tool("verify")[0], 0)

    def test_a_partial_or_failed_check_is_not_recorded(self):
        for change in (lambda text: text.replace("| nbt-gate | pass", "| nbt-gate | **FAIL**").replace("PASSED", "FAILED"),
                       lambda text: text.replace("- EntryNav2: NBT Manager 1.2.3 (`c.nbtr`)\n", ""),
                       lambda text: text.replace("| evo-sweep | pass | 1.0 | ok |\n", ""),
                       lambda text: text.replace("| nbt-idrive | pass | 1.0 | ok |\n", ""),
                       lambda text: text.replace("| evo-apps |", "| evo-other |"),
                       # An older simulator's report: no commit.
                       lambda text: text.replace("- Simulator: COMMIT, known problems KNOWN\n", ""),
                       # Done again, and not said how it failed at first.
                       lambda text: text.replace("| evo-sweep | pass | 1.0 | ok |",
                                                 "| evo-sweep | pass | 1.0 | failed at first (evo-sweep.log), then done again several times: ok |")):
            self.write(change)
            status, output = self.tool("record", self.report)
            self.assertEqual(status, 1, output)
        self.assertFalse((self.root / "release/simulator-check.txt").exists())

    def test_sources_that_moved_during_the_check_are_not_recorded(self):
        checked = self.tool("digest")[1].strip()
        (self.root / "src/a.cpp").write_text("two\n")
        self.commit()
        self.assertEqual(self.tool("record", self.report, checked)[0], 1)

    def test_a_record_without_every_step_or_written_by_hand_is_refused(self):
        self.assertEqual(self.recorded()[0], 0)
        good = (self.root / "release/simulator-check.txt").read_text()
        sources = good.split("sources=")[1][:64]
        # What passed until now: the digest and three units, as the record of 0.57.1 and any hand could write.
        old = f"sources={sources}\n" + "".join(f"unit={unit}: NBT Manager 1\n" for unit in ("NBT EVO", "NBT", "EntryNav2"))
        for change, said in ((lambda text: old, "does not name the simulator's commit"),
                             (lambda text: old + "".join(line + "\n" for line in good.splitlines() if line.startswith("pass=")),
                              "does not name the simulator's commit"),
                             (lambda text: good.replace("pass=evo-update\n", ""), "missing ['evo-update']"),
                             (lambda text: good.replace("pass=evo-guard\n", ""), "missing ['evo-guard']"),
                             (lambda text: good.replace("pass=nbt-idrive\n", ""), "missing ['nbt-idrive']"),
                             (lambda text: good + "pass=evo-gate\n", "twice ['evo-gate', 'evo-gate']"),
                             (lambda text: good + "pass=evo-more\n", "['evo-more']"),
                             (lambda text: good + "again=evo-gate: it was fine\n", "lines not understood"),
                             (lambda text: good + "note=fine\n", "lines not understood ['note']"),
                             (lambda text: good.replace("unit=NBT: ", "unit=Other: "), "no record of a full")):
            self.rewrite(change)
            status, output = self.tool("verify", "--simulator", self.simulator)
            self.assertEqual(status, 1, output)
            self.assertIn(said, output)
        self.rewrite(lambda text: good)
        self.assertEqual(self.tool("verify", "--simulator", self.simulator)[0], 0)

    def test_a_step_of_nbt_evo_done_again_needs_its_reason(self):
        def again(step):
            return lambda text: text.replace("\nPASSED", f"- Again: {step}: 3 runs, at first: FAIL doom: not started\n\nPASSED")
        # Another unit's: recorded and said, not refused.
        self.write(again("entrynav2-sweep"))
        status, output = self.recorded()
        self.assertEqual(status, 0, output)
        self.assertIn("entrynav2-sweep passed after 3 runs, at first: FAIL doom: not started\n", output)
        self.write(again("evo-sweep"))
        self.assertIn("evo-sweep failed at first: no release with this record", self.tool("record", self.report)[1])
        self.commit()
        self.assertIn("again=evo-sweep: 3 runs, at first: FAIL doom: not started\n",
                      (self.root / "release/simulator-check.txt").read_text())
        status, output = self.tool("verify")
        self.assertEqual(status, 1, output)
        self.assertIn("['evo-sweep'] failed, then passed when done again", output)
        sources = self.tool("digest")[1].strip()
        retries = self.root / "release/simulator-retries.txt"
        # Another check's line, another step's: no.
        for line in (f"{'0' * 12} evo-sweep: the image was old", f"{sources[:12]} evo-gate: the image was old"):
            retries.write_text(f"# reasons\n{line}\n")
            self.commit()
            self.assertEqual(self.tool("verify")[0], 1, line)
        retries.write_text(f"{sources[:12]} evo-sweep\n")  # no reason
        self.commit()
        self.assertIn("simulator-retries.txt:1: not", self.tool("verify")[1])
        retries.write_text(f"# reasons\n{sources[:12]} evo-sweep: QEMU ran out of disk, nothing of the manager\n")
        self.commit()
        status, output = self.tool("verify", "--simulator", self.simulator)
        self.assertEqual(status, 0, output)
        self.assertIn("evo-sweep passed after 3 runs", output)

    def test_the_record_is_bound_to_the_simulator_that_ran(self):
        # Known problems added for the check and never committed: a failure let through.
        self.write(known=hashlib.sha256(b"[{}]\n").hexdigest())
        status, output = self.recorded()
        self.assertEqual(status, 1, output)
        self.assertIn("other known problems", output)
        # A commit the simulator's main branch does not have.
        self.write(commit="1" * 40)
        status, output = self.recorded()
        self.assertEqual(status, 1, output)
        self.assertIn("is not on its main branch", output)
        self.write()
        self.assertEqual(self.recorded()[0], 0)
        # The simulator moved on since: still its commit.
        (self.simulator / "host/nbtsim/known-problems.json").write_text("[{}]\n")
        self.commit(self.simulator)
        self.assertEqual(self.tool("verify", "--simulator", self.simulator)[0], 0)

    def test_every_step_the_last_check_recorded_is_expected(self):
        """STEPS is the one list: the record in the repository names no step it lacks."""
        text = (ROOT / "tools/simulator_check.py").read_text()
        steps = re.findall(r'"((?:evo|nbt|entrynav2)-[a-z]+)"', text.split("STEPS = ")[1].split("UNITS")[0])
        recorded = re.findall(r"^pass=(.*)$", (ROOT / "release/simulator-check.txt").read_text(), re.M)
        self.assertEqual(len(steps), 13)
        self.assertLessEqual(set(recorded), set(steps))


class Workflows(unittest.TestCase):
    def test_signing_waits_for_the_tests_and_the_simulator(self):
        text = (ROOT / ".github/workflows/release.yml").read_text()
        jobs = dict(re.findall(r"^  ([a-z0-9-]+):\n((?:(?:    .*)?\n)+)", text.split("\njobs:\n")[1], re.M))
        needs = re.search(r"^    needs: \[(.*)\]", jobs["sign"], re.M)[1].split(", ")
        self.assertLessEqual({"ci", "simulator"}, set(needs))
        self.assertIn("uses: ./.github/workflows/ci.yml", jobs["ci"])
        self.assertRegex(jobs["ci"], r"with:\n      release: true\n")
        self.assertIn("tools/simulator_check.py verify --simulator simulator\n", jobs["simulator"])
        self.assertIn("repository: NBTFoundry/simulator\n", jobs["simulator"])
        self.assertIn("fetch-depth: 0\n", jobs["simulator"])
        for job in jobs:
            if job != "version":
                self.assertRegex(jobs[job], r"needs: (\[.*\bversion\b.*\]|version|publish)\n", job)
        for gate in ("sign", "ci", "simulator"):
            self.assertNotIn("continue-on-error", jobs[gate])
            self.assertNotRegex(jobs[gate], r"if: .*(always|cancelled)\(")
        ci = (ROOT / ".github/workflows/ci.yml").read_text()
        self.assertIn("workflow_call:", ci)
        self.assertIn("actions/previous-tests\n", ci)
        self.assertNotIn("continue-on-error", ci)
        # A release's tests: nothing unstable, nothing skipped, in all three jobs.
        self.assertIn("      release:\n", ci.split("workflow_call:")[1].split("permissions:")[0])
        self.assertRegex(ci, r"\n    env:\n      NBT_RELEASE_TESTS: \$\{\{ inputs.release && '1' \|\| '' \}\}\n    steps:")
        self.assertIn("python3 manager/tools/check_tests_kept.py --fetch\n", ci)
        self.assertRegex(ci, r"if: github.event_name == 'push' && github.ref == 'refs/heads/main'\n(.*\n)+? +"
                             r'run: python3 tools/check_fix_tests.py "\$BEFORE" "\$GITHUB_SHA"\n')
        # What the self test's tests need is built wherever the tests run.
        make = (ROOT / "Makefile").read_text()
        self.assertRegex(make, r"\ntest: .*\n\t\+\$\(MAKE\) selftest-host\n")
        self.assertRegex(make, r"\ntest-asan:\n(\t.*\n)*\t.*HOST_CXX='\$\(CXX\) -fsanitize=address,undefined -no-pie' test\n")
        skips = [line for line in (ROOT / "release/allowed-skips.txt").read_text().splitlines()
                 if line and not line.startswith("#")]
        for line in skips:
            self.assertRegex(line, r"^test_\w+\.\w+\.test_\w+: \S.{10,}$")

    def test_main_builds_the_qnx_units_as_a_release_does(self):
        # 1 Jan: the image lacked a header the x86 build had begun to need, seen on v0.60.10's tag.
        folder = ROOT / ".github/workflows"
        qnx = (folder / "build-qnx.yml").read_text()
        release = (folder / "release.yml").read_text()
        self.assertIn("    uses: ./.github/workflows/build-qnx.yml\n", release)
        self.assertNotIn("qnx65-build@", release)
        triggers = qnx.split("\non:\n")[1].split("\npermissions:")[0]
        self.assertIn("  push:\n    branches: [main]\n", triggers)
        self.assertNotIn("pull_request", triggers)
        ignored = re.findall(r'^      - "?([^"\n]+)"?$', triggers, re.M)
        self.assertTrue(ignored)
        for built in ("src", "plugin", "include", "third_party", "ci", "tools", "apps", "sdk.ref", "Makefile", ".github"):
            self.assertFalse([path for path in ignored if path.split("/")[0] == built], built)
        self.assertIn("cpu: [armle-v7, x86]\n", qnx)
        self.assertNotIn("continue-on-error", qnx)
        # One image, in both workflows that pull it.
        image = r"ghcr\.io/nbtfoundry/qnx65-build@sha256:[0-9a-f]{64}"
        used = re.findall(image, qnx) + re.findall(image, (folder / "app-release.yml").read_text())
        self.assertGreaterEqual(len(used), 2)
        self.assertEqual(len(set(used)), 1)

    def test_a_release_refuses_old_copies_of_the_bridge_s_readers(self):
        ci = (ROOT / ".github/workflows/ci.yml").read_text()
        step = ci.split("name: The SDK's copies of the bridge's readers\n        run: |\n")[1].split("\n      - ")[0]
        script = "\n".join(line[10:] for line in step.splitlines())
        with tempfile.TemporaryDirectory() as folder:
            make = Path(folder) / "make"
            for same, release, code, says in ((True, "1", 0, ""), (True, "", 0, ""),
                                              (False, "1", 1, "::error::"), (False, "", 0, "::warning::")):
                make.write_text(f"#!/bin/sh\n[ \"$1 $2 $3 $4\" = '-s -C sdk check-readers' ] || exit 9\nexit {0 if same else 2}\n")
                make.chmod(0o755)
                done = subprocess.run(["bash", "-e", "-o", "pipefail", "-c", script], capture_output=True, text=True,
                                      env=dict(os.environ, PATH=f"{folder}:{os.environ['PATH']}", NBT_RELEASE_TESTS=release))
                self.assertEqual(done.returncode, code, done.stdout + done.stderr)
                self.assertEqual(done.stdout.startswith(says) if says else done.stdout, True if says else "")

    def test_a_stalled_fetch_fails_instead_of_hanging(self):
        # 28 Dec: a submodule fetch hung for 20 minutes, up to the job's own limit.
        for name in ("ci", "release", "build-qnx"):
            head = (ROOT / f".github/workflows/{name}.yml").read_text().split("\njobs:\n")[0]
            env = head.split("\nenv:\n")[1].split("\n\n")[0]
            self.assertRegex(env, r'  GIT_HTTP_LOW_SPEED_LIMIT: "[1-9]\d*"', name)
            self.assertRegex(env, r'  GIT_HTTP_LOW_SPEED_TIME: "[1-9]\d?"', name)


class TestRunner(unittest.TestCase):
    def run_tests(self, body, *args, files=None, **env):
        with tempfile.TemporaryDirectory() as folder:
            tests = Path(folder) / "tests"
            tests.mkdir()
            (tests / "test_sample.py").write_text(
                "from pathlib import Path\nimport unittest\n\nruns = Path(__file__).with_name('runs')\n\n\n"
                "class Sample(unittest.TestCase):\n    def test_one(self):\n"
                "        with runs.open('a') as log:\n            log.write('.')\n"
                f"        self.assertTrue({body}, 'broken')\n\n"
                "    def test_two(self):\n        pass\n")
            for name, text in (files or {}).items():
                (Path(folder) / name).parent.mkdir(exist_ok=True)
                (Path(folder) / name).write_text(text)
            summary = Path(folder) / "summary.md"
            done = subprocess.run([sys.executable, ROOT / "tools/run_tests.py", "--tests", tests, *args],
                                  env=clean(GITHUB_ACTIONS="true", GITHUB_STEP_SUMMARY=str(summary), **env),
                                  capture_output=True, text=True, check=False)
            return done.returncode, done.stdout + done.stderr + (summary.read_text() if summary.exists() else "")

    def test_a_failure_fails_the_run_and_an_unstable_test_is_named(self):
        name = "test_one (test_sample.Sample.test_one)"
        status, output = self.run_tests("False")
        self.assertEqual(status, 1, output)
        self.assertIn(f"FAILED: {name}\n", output)
        self.assertNotIn("UNSTABLE", output)
        # Wrong once in a while: it must hold five times by itself, and is said.
        status, output = self.run_tests("len(runs.read_text()) != 1")
        self.assertEqual(status, 0, output)
        self.assertIn(f"UNSTABLE: {name}: failed once", output)
        self.assertIn(f"::warning title=Unstable test::{name}", output)
        self.assertIn(f"- unstable: `{name}`\n", output)
        status, output = self.run_tests("len(runs.read_text()) not in (1, 5)")
        self.assertEqual(status, 1, output)
        self.assertIn(f"FAILED: {name}\n", output)

    def test_an_unstable_test_fails_a_release(self):
        for how in (dict(NBT_RELEASE_TESTS="1"), dict(args=["--release"])):
            status, output = self.run_tests("len(runs.read_text()) != 1", *how.pop("args", []), **how)
            self.assertEqual(status, 1, output)
            self.assertIn("UNSTABLE: test_one (test_sample.Sample.test_one): failed once", output)
            self.assertIn("run_tests: no release: 1 unstable, 0 skipped and not allowed", output)
        status, output = self.run_tests("True", NBT_RELEASE_TESTS="1")
        self.assertEqual(status, 0, output)
        self.assertIn("Ran 2 tests", output)
        self.assertIn("0 skipped, 0 unstable, 0 failed", output)

    def test_a_skipped_test_fails_a_release_unless_it_is_allowed(self):
        name = "test_one (test_sample.Sample.test_one)"
        # By itself, with a docstring (unittest then writes two lines), and a whole class.
        for body in ("self.skipTest('no tool')", '"""Words."""\n        self.skipTest(\'no tool\')'):
            body = f"True)\n        {body}\n        self.assertTrue(True"
            status, output = self.run_tests(body)
            self.assertEqual(status, 0, output)  # any other run: said, at its end
            self.assertIn("1 skipped, 0 unstable, 0 failed", output)
            self.assertIn(f"SKIPPED: {name}: 'no tool': not in release/allowed-skips.txt\n", output)
            self.assertIn(f"::warning title=Skipped test::{name}", output)
            self.assertIn(f"- skipped: `{name}`\n", output)
            status, output = self.run_tests(body, "--release")
            self.assertEqual(status, 1, output)
            self.assertIn("run_tests: no release: 0 unstable, 1 skipped and not allowed", output)
            # Another test's line does not allow it.
            allowed = {"release/allowed-skips.txt": "# why\ntest_sample.Sample.test_two: the tool is not free\n"}
            self.assertEqual(self.run_tests(body, "--release", files=allowed)[0], 1)
            allowed = {"release/allowed-skips.txt": "# why\ntest_sample.Sample.test_one: the tool is not free\n"}
            status, output = self.run_tests(body, "--release", files=allowed)
            self.assertEqual(status, 0, output)
            self.assertIn(f"SKIPPED: {name}: 'no tool': allowed, the tool is not free\n", output)
        # No reason, no list.
        status, output = self.run_tests("True", files={"release/allowed-skips.txt": "test_sample.Sample.test_one\n"})
        self.assertEqual(status, 1, output)
        self.assertIn("allowed-skips.txt:1: not", output)

    def test_a_test_meant_to_change_is_left_out_of_the_previous_release_s_tests(self):
        lines = {"release/changed-tests.txt": "# what changed\nv1.2.2 tests/test_old.py: a whole file, before\n"
                 "v1.2.3 tests/test_sample.py::Sample.test_one: it rings twice now\n"}
        self.assertEqual(self.run_tests("False", files=lines)[0], 1)  # this release's own tests: it runs
        self.assertEqual(self.run_tests("False", files=lines, NBT_PREVIOUS_TESTS="v1.2.2")[0], 1)  # another release's line
        status, output = self.run_tests("False", files=lines, NBT_PREVIOUS_TESTS="v1.2.3", NBT_RELEASE_TESTS="1")
        self.assertEqual(status, 0, output)
        self.assertIn("Ran 1 tests", output)  # the rest of its file still runs
        self.assertIn("MEANT TO CHANGE: test_sample.Sample.test_one of v1.2.3 was not run: it rings twice now\n", output)

    def test_a_test_meant_to_change_is_left_out_of_the_classes_that_inherit_it(self):
        # 0.60.9: a class that runs another's tests with a real window ran the changed one still.
        more = {"tests/test_more.py": "import test_sample\n\n\nclass More(test_sample.Sample):\n"
                "    def test_three(self):\n        pass\n"}
        line = {"release/changed-tests.txt": "v1.2.3 tests/test_sample.py::Sample.test_one: it rings twice now\n"}
        self.assertEqual(self.run_tests("False", files={**more, **line})[0], 1)
        status, output = self.run_tests("False", files={**more, **line}, NBT_PREVIOUS_TESTS="v1.2.3")
        self.assertEqual(status, 0, output)
        self.assertIn("Ran 3 tests", output)  # test_two in each class, and test_three

    def test_the_previous_release_s_tests_are_the_ones_beside_the_linked_tools(self):
        """previous_tests.py links tools/ into its mirror; until 0.57.1 the runner followed the link and ran
        this repository's Python tests in place of the last release's."""
        with tempfile.TemporaryDirectory() as folder:
            mirror = Path(folder) / "manager"
            (mirror / "tests").mkdir(parents=True)
            (mirror / "tools").symlink_to(ROOT / "tools")
            (mirror / "tests/test_old.py").write_text(
                "import unittest\n\n\nclass Old(unittest.TestCase):\n    def test_of_the_last_release(self):\n        pass\n")
            for command in (["tools/run_tests.py"], [mirror / "tools/run_tests.py"]):
                done = subprocess.run([sys.executable, *command], cwd=mirror, env=clean(), capture_output=True,
                                      text=True, check=False)
                self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
                self.assertIn("ok test_old.Old (1 tests", done.stdout)
                self.assertIn("Ran 1 tests", done.stdout)


class Repository(unittest.TestCase):
    """A small repository for the checks that read git."""

    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name)
        git(self.root, "init", "-q", "-b", "main")

    def commit(self, message="change", **files):
        for name, text in files.items():
            path = self.root / FILES[name]
            path.parent.mkdir(parents=True, exist_ok=True)
            if text is None:
                path.unlink()
            else:
                path.write_text(text)
        git(self.root, "add", "-A")
        git(self.root, "commit", "-q", "--allow-empty", "-m", message)
        return git(self.root, "rev-parse", "HEAD").strip()

    def tool(self, name, *args):
        done = subprocess.run([sys.executable, ROOT / "tools" / name, *args], cwd=self.root,
                              capture_output=True, text=True, check=False)
        return done.returncode, done.stdout + done.stderr


FILES = {"tests__test_bell_py": "tests/test_bell.py",
         "tests__test_horn_cpp": "tests/test_horn.cpp",
         "tests__helper_py": "tests/helper.py",
         "release__changed_tests_txt": "release/changed-tests.txt",
         "tests__test_new_py": "tests/test_new.py",
         "src__a_cpp": "src/a.cpp",
         "tests__test_a_py": "tests/test_a.py",
         "plugin__b_cpp": "plugin/b.cpp",
         "tests__fixtures__b_txt": "tests/fixtures/b.txt",
         "docs__a_md": "docs/a.md",
         "tools__a_py": "tools/a.py",
         "plugin__README_md": "plugin/README.md"}
PYTHON = ("import unittest\n\n\nclass Bell(unittest.TestCase):\n    def test_rings(self):\n        pass\n\n"
          "    def test_stops(self):\n        pass\n\n    def helper(self):\n        pass\n")
CXX = ("static int helper(int a) {\n    return a;\n}\n\nstatic void test_one() {\n    assert(helper(1));\n}\n\n"
       "void testTwo(void) {\n    assert(helper(2));\n}\n\nint main() {\n    test_one();\n    testTwo();\n    return 0;\n}\n")


class TestsKept(Repository):
    """tools/check_tests_kept.py: no test of the last release goes away unsaid."""

    def setUp(self):
        super().setUp()
        self.commit(tests__test_bell_py=PYTHON, tests__test_horn_cpp=CXX, tests__helper_py="x = 1\n",
                    release__changed_tests_txt="# lines\nv0.56.1 tests/test_app_host.py: a whole file, from before\n")
        git(self.root, "tag", "v1.2.3")

    def kept(self, lines="", **files):
        self.commit(release__changed_tests_txt="# lines\n" + lines, **files)
        return self.tool("check_tests_kept.py", "--root", self.root)

    def test_a_test_that_goes_away_is_named(self):
        self.assertEqual(self.kept(), (0, "check_tests_kept: OK, the 5 tests of v1.2.3 are all here or named\n"))
        # More tests, other files, a changed test: nothing to say.
        more = PYTHON.replace("    def helper", "    def test_more(self):\n        pass\n\n    def helper")
        self.assertEqual(self.kept(tests__test_bell_py=more.replace("pass", "self.assertTrue(1)", 1),
                                   tests__helper_py=None, tests__test_new_py=PYTHON)[0], 0)
        # Renamed, so that as many remain: gone all the same.
        status, output = self.kept(tests__test_bell_py=PYTHON.replace("test_stops", "test_ends"))
        self.assertEqual(status, 1, output)
        self.assertIn("check_tests_kept: tests/test_bell.py::Bell.test_stops of v1.2.3 is gone\n", output)
        named = "v1.2.3 tests/test_bell.py::Bell.test_stops: the bell has no stop any more\n"
        self.assertEqual(self.kept(named)[0], 0)
        # A line for another release, or naming what was no test: no.
        self.assertEqual(self.kept(named.replace("v1.2.3", "v1.2.2"))[0], 1)
        status, output = self.kept(named + "v1.2.3 tests/test_bell.py::Bell.test_never: a typo\n")
        self.assertEqual(status, 1, output)
        self.assertIn("tests/test_bell.py::Bell.test_never is no test of v1.2.3", output)

    def test_a_file_that_goes_away_names_each_of_its_tests(self):
        status, output = self.kept(tests__test_horn_cpp=None)
        self.assertEqual(status, 1, output)
        for test in ("test_one", "testTwo", "main"):
            self.assertIn(f"tests/test_horn.cpp::{test} of v1.2.3 is gone (the file is)\n", output)
        lines = "".join(f"v1.2.3 tests/test_horn.cpp::{test}: the horn is gone\n" for test in ("test_one", "testTwo"))
        self.assertEqual(self.kept(lines)[0], 1)
        self.assertEqual(self.kept(lines + "v1.2.3 tests/test_horn.cpp::main: the horn is gone\n")[0], 0)

    def test_a_whole_file_is_no_longer_taken(self):
        status, output = self.kept("v1.2.3 tests/test_bell.py: its tests changed\n")
        self.assertEqual(status, 1, output)
        self.assertIn("changed-tests.txt:2: tests/test_bell.py is a whole file: name each test", output)
        self.assertEqual(self.kept("v0.56.1 tests/test_bridge.cpp: from before\n")[0], 0)
        self.assertEqual(self.kept("v0.57.0 tests/test_bridge.cpp: the same file, later\n")[0], 1)
        status, output = self.kept("tests/test_bell.py::Bell.test_stops: no tag\n")
        self.assertEqual(status, 1, output)
        self.assertIn("changed-tests.txt:2: not '<tag> tests/<file>::<test>: <reason>'", output)

    def test_in_a_named_c_file_only_the_named_test_differs(self):
        named = "v1.2.3 tests/test_horn.cpp::test_one: the horn is louder\n"
        self.assertEqual(self.kept(named, tests__test_horn_cpp=CXX.replace("helper(1)", "helper(3)"))[0], 0)
        status, output = self.kept(named, tests__test_horn_cpp=CXX.replace("helper(1)", "helper(3)").replace("helper(2)", "true"))
        self.assertEqual(status, 1, output)
        self.assertIn("tests/test_horn.cpp::testTwo changed too: changed-tests.txt names only ['test_one']", output)

    def test_the_release_s_own_commit_is_compared_with_the_one_before(self):
        self.commit(tests__test_bell_py=PYTHON.replace("test_stops", "test_ends"))
        git(self.root, "tag", "v1.2.4")
        status, output = self.tool("check_tests_kept.py", "--root", self.root)
        self.assertEqual(status, 1, output)
        self.assertIn("Bell.test_stops of v1.2.3 is gone", output)
        (self.root / "tests/test_bell.py").write_text(PYTHON.replace("test_rings", "test_sounds"))  # work on top of it
        self.assertIn("Bell.test_ends of v1.2.4 is gone", self.tool("check_tests_kept.py", "--root", self.root)[1])

    def test_the_repository_s_own_list(self):
        """release/changed-tests.txt here: one test a line, but for the six whole files of before."""
        sys.path.insert(0, str(ROOT / "tools"))
        self.addCleanup(sys.path.remove, str(ROOT / "tools"))
        import check_tests_kept
        self.assertEqual(check_tests_kept.meant(ROOT, "")[1], [])
        self.assertEqual(len(check_tests_kept.WHOLE), 6)
        whole = [line for line in (ROOT / "release/changed-tests.txt").read_text().splitlines()
                 if line.startswith("v") and "::" not in line.split(": ")[0]]
        self.assertEqual(len(whole), 6)
        # As the SDK's previous_tests.py reads a line today: taken, and no file of that name.
        line = re.compile(r"(v\S+)\s+(tests/\S+):\s+(\S.*)")
        for text in (ROOT / "release/changed-tests.txt").read_text().splitlines():
            if text and not text.startswith("#"):
                self.assertTrue(line.fullmatch(text), text)


class FixTests(Repository):
    """tools/check_fix_tests.py: a test with every fix."""

    def test_a_change_of_the_code_brings_a_test_or_says_why_not(self):
        base = self.commit(src__a_cpp="1\n", tests__test_a_py="1\n")
        self.assertEqual(self.tool("check_fix_tests.py", base, base), (0, "check_fix_tests: OK, 0 commits\n"))
        self.assertEqual(self.tool("check_fix_tests.py", "0" * 40, base)[0], 0)
        good = [self.commit(src__a_cpp="2\n", tests__test_a_py="2\n"),
                self.commit(plugin__b_cpp="2\n", tests__fixtures__b_txt="2\n"),
                self.commit(docs__a_md="2\n", tools__a_py="2\n", plugin__README_md="2\n"),
                self.commit("Move a comment\n\nWords.\n\nNo-test: only a comment moved", src__a_cpp="3\n")]
        self.assertEqual(self.tool("check_fix_tests.py", base, good[-1]), (0, "check_fix_tests: OK, 4 commits\n"))
        bad = [self.commit("Fix the bell", src__a_cpp="4\n"),
               self.commit("Fix the horn\n\nNo-test:", plugin__b_cpp="4\n"),
               self.commit("Fix the light\n\nNo-test: in the text, not at the end\n\nMore words.", src__a_cpp="5\n")]
        # Its test in the next commit: said of the first all the same.
        last = self.commit(tests__test_a_py="5\n")
        status, output = self.tool("check_fix_tests.py", base, last)
        self.assertEqual(status, 1, output)
        for subject in ("Fix the bell", "Fix the horn", "Fix the light"):
            self.assertIn(f" {subject}: changes src/ or plugin/ and no file of tests/\n", output)
        self.assertEqual(output.count("changes src/"), 3)
        self.assertEqual(self.tool("check_fix_tests.py", bad[-1], last)[0], 0)
        # A range git does not know fails.
        self.assertEqual(self.tool("check_fix_tests.py", "1" * 40, last)[0], 1)


class KeptBehaviour(unittest.TestCase):
    def test_every_kept_behaviour_has_its_test(self):
        # Run as the last release's test (NBT_PREVIOUS_TESTS, beside that release's tests/):
        # the list as that release had it, since rows added since name tests it had not.
        tag = os.environ.get("NBT_PREVIOUS_TESTS")
        listed = (subprocess.run(["git", "-C", str(ROOT), "show", f"{tag}:docs/kept-behaviour.md"],
                                 capture_output=True, text=True, check=True).stdout
                  if tag else (ROOT / "docs/kept-behaviour.md").read_text())
        rows = re.findall(r"^\| (?!What|---)([^|]+) \|[^|]*\| (.+) \|$", listed, re.M)
        self.assertGreater(len(rows), 15)
        for what, cell in rows:
            named = re.findall(r"`(tests/[\w./]+): (\w+)`", cell)
            self.assertTrue(named, f"no test: {what}")
            for path, name in named:
                text = (ROOT / path).read_text()
                self.assertRegex(text, rf"(def|void|int) {name}\(", f"{what}: {path} has no {name}")


if __name__ == "__main__":
    unittest.main()
