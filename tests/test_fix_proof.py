# SPDX-License-Identifier: MPL-2.0
"""tools/fix_proof.py on a small repository: a test that passes without its fix is told."""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

TOOL = Path(__file__).resolve().parents[1] / "tools/fix_proof.py"
TEST = '''import os, unittest
class T(unittest.TestCase):
    def test_old(self):
        self.assertTrue(True)
    def test_answer(self):
        with open(os.environ["NBT_BUILD_DIR"] + "/manager-gui-host") as built:
            self.assertEqual(built.read().strip(), "%s")
'''


class FixProofTests(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name) / "manager"
        for part in ("src", "tests", "tools", "third_party/zstd", "../sdk"):
            (self.root / part).mkdir(parents=True)
        shutil.copy(TOOL, self.root / "tools")
        (self.root / "Makefile").write_text("host:\n\tmkdir -p $(BUILD_DIR)\n"
                                            "\tcp src/answer $(BUILD_DIR)/manager-gui-host\n")
        subprocess.run(["git", "init", "-q", "-b", "main", self.root], check=True)
        self.first = self.commit("first", "1", TEST % "1")

    def commit(self, message, answer, test):
        (self.root / "src/answer").write_text(answer + "\n")
        (self.root / "tests/test_answer.py").write_text(test)
        for args in (["add", "-A"], ["-c", "user.name=t", "-c", "user.email=t@example.org", "-c",
                                    "commit.gpgsign=false", "commit", "-q", "-m", message]):
            subprocess.run(["git", "-C", self.root, *args], check=True)
        return subprocess.run(["git", "-C", self.root, "rev-parse", "HEAD"], check=True, capture_output=True,
                              text=True).stdout.strip()

    def prove(self):
        done = subprocess.run([sys.executable, self.root / "tools/fix_proof.py", self.first, "HEAD"],
                              cwd=self.root, capture_output=True, text=True, check=False)
        return done.returncode, done.stdout + done.stderr

    def test_a_fix_with_a_test_that_fails_without_it_is_proven(self):
        self.commit("fix", "2", TEST % "2")
        status, said = self.prove()
        self.assertEqual(status, 0, said)
        self.assertIn("1 of 1 tests fail without it: test_answer.T.test_answer", said)

    def test_a_test_that_passes_without_its_fix_is_told(self):
        self.commit("fix", "1 ", TEST % "1" + "    def test_more(self):\n        self.assertTrue(1)\n")
        status, said = self.prove()
        self.assertEqual(status, 1, said)
        self.assertIn("all 1 of its tests pass without it", said)

    def test_a_reason_in_the_message_is_taken(self):
        self.commit("fix\n\nNo-proof: nothing to measure here", "1 ", TEST % "1" + "# more\n")
        status, said = self.prove()
        self.assertEqual(status, 0, said)
        self.assertIn("not proven", said)


if __name__ == "__main__":
    unittest.main()
