# SPDX-License-Identifier: MPL-2.0
"""Nothing is signed without the tests and the simulator (docs/manager-release.md, "Gates"), and
what a driver relies on keeps its test (docs/kept-behaviour.md)."""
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

| Step | Result | Minutes | Summary |
| --- | --- | --- | --- |
""" + "".join(f"| {unit}-{part} | pass | 1.0 | ok |\n" for unit in ("evo", "nbt", "entrynav2")
              for part in ("gate", "sweep")) + "\nPASSED\n"


class SimulatorRecord(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name)
        for name in ("tools", "src", "docs", "release/notes"):
            (self.root / name).mkdir(parents=True)
        shutil.copy2(ROOT / "tools/simulator_check.py", self.root / "tools")
        (self.root / "src/a.cpp").write_text("one\n")
        (self.root / "sdk.ref").write_text("0" * 40 + "\n")
        self.git("init", "-q", "-b", "main")
        self.commit()
        self.report = self.root / ".git/report.md"
        self.report.write_text(REPORT)

    def git(self, *args):
        subprocess.run(["git", "-C", self.root, "-c", "user.name=t", "-c", "user.email=t@example.org",
                        "-c", "commit.gpgsign=false", *args], check=True, capture_output=True)

    def commit(self):
        self.git("add", "-A")
        self.git("commit", "-q", "-m", "change")

    def tool(self, *args):
        done = subprocess.run([sys.executable, self.root / "tools/simulator_check.py", *args],
                              capture_output=True, text=True, check=False)
        return done.returncode, done.stdout + done.stderr

    def test_only_the_checked_sources_are_released(self):
        self.assertEqual(self.tool("verify")[0], 1)  # never checked
        self.assertEqual(self.tool("record", self.report)[0], 0)
        self.commit()
        self.assertEqual(self.tool("verify"), (0, "simulator_check: OK, these sources passed on NBT EVO, NBT, EntryNav2\n"))
        (self.root / "docs/a.md").write_text("words\n")
        (self.root / "release/notes/1.2.3.md").write_text("words\n")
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
        for broken in (REPORT.replace("| nbt-gate | pass", "| nbt-gate | **FAIL**").replace("PASSED", "FAILED"),
                       REPORT.replace("- EntryNav2: NBT Manager 1.2.3 (`c.nbtr`)\n", ""),
                       REPORT.replace("| evo-sweep | pass | 1.0 | ok |\n", "")):
            self.report.write_text(broken)
            status, output = self.tool("record", self.report)
            self.assertEqual(status, 1, output)
        self.assertFalse((self.root / "release/simulator-check.txt").exists())

    def test_sources_that_moved_during_the_check_are_not_recorded(self):
        checked = self.tool("digest")[1].strip()
        (self.root / "src/a.cpp").write_text("two\n")
        self.commit()
        self.assertEqual(self.tool("record", self.report, checked)[0], 1)


class Workflows(unittest.TestCase):
    def test_signing_waits_for_the_tests_and_the_simulator(self):
        text = (ROOT / ".github/workflows/release.yml").read_text()
        jobs = dict(re.findall(r"^  ([a-z0-9-]+):\n((?:(?:    .*)?\n)+)", text.split("\njobs:\n")[1], re.M))
        needs = re.search(r"^    needs: \[(.*)\]", jobs["sign"], re.M)[1].split(", ")
        self.assertLessEqual({"ci", "simulator"}, set(needs))
        self.assertIn("uses: ./.github/workflows/ci.yml", jobs["ci"])
        self.assertIn("tools/simulator_check.py verify", jobs["simulator"])
        for gate in ("sign", "ci", "simulator"):
            self.assertNotIn("continue-on-error", jobs[gate])
            self.assertNotRegex(jobs[gate], r"if: .*(always|cancelled)\(")
        ci = (ROOT / ".github/workflows/ci.yml").read_text()
        self.assertIn("workflow_call:", ci)
        self.assertIn("actions/previous-tests\n", ci)
        self.assertNotIn("continue-on-error", ci)


class TestRunner(unittest.TestCase):
    def run_tests(self, body):
        with tempfile.TemporaryDirectory() as folder:
            tests = Path(folder) / "tests"
            tests.mkdir()
            (tests / "test_sample.py").write_text(
                "from pathlib import Path\nimport unittest\n\nruns = Path(__file__).with_name('runs')\n\n\n"
                "class Sample(unittest.TestCase):\n    def test_one(self):\n"
                "        with runs.open('a') as log:\n            log.write('.')\n"
                f"        self.assertTrue({body}, 'broken')\n")
            done = subprocess.run([sys.executable, ROOT / "tools/run_tests.py", "--tests", tests],
                                  env=dict(os.environ, GITHUB_ACTIONS="true"), capture_output=True, text=True,
                                  check=False)
            return done.returncode, done.stdout + done.stderr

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
        status, output = self.run_tests("len(runs.read_text()) not in (1, 5)")
        self.assertEqual(status, 1, output)
        self.assertIn(f"FAILED: {name}\n", output)


class KeptBehaviour(unittest.TestCase):
    def test_every_kept_behaviour_has_its_test(self):
        rows = re.findall(r"^\| (?!What|---)([^|]+) \|[^|]*\| (.+) \|$",
                          (ROOT / "docs/kept-behaviour.md").read_text(), re.M)
        self.assertGreater(len(rows), 15)
        for what, cell in rows:
            named = re.findall(r"`(tests/[\w./]+): (\w+)`", cell)
            self.assertTrue(named, f"no test: {what}")
            for path, name in named:
                text = (ROOT / path).read_text()
                self.assertRegex(text, rf"(def|void|int) {name}\(", f"{what}: {path} has no {name}")


if __name__ == "__main__":
    unittest.main()
