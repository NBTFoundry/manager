# SPDX-License-Identifier: MPL-2.0
"""Exercise the original NBT menu using a fake GLES driver on Linux."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
SDK = Path(os.environ.get("NBT_SDK_DIR", ROOT.parent / "sdk")).resolve()


class GlesMenuTest(unittest.TestCase):
    def test_binary_only_and_compiler_menu(self):
        with tempfile.TemporaryDirectory() as work:
            exe = Path(work) / "gles-menu"
            cxx = shlex.split(os.environ.get("CXX", "g++"))
            subprocess.run(cxx + [
                "-std=c++11", "-O1", "-fno-exceptions", "-fno-rtti", "-Wall", "-Wextra",
                "-Werror", "-UNDEBUG", "-rdynamic", "-Wl,--wrap=fopen,--wrap=dlsym",
                "-Iinclude", "-Isrc/gui", "-idirafter", str(SDK / "include"),
                "src/gui/screen_gles.cpp", "tests/gles_menu_host.cpp", "-ldl", "-o", str(exe)
            ], cwd=ROOT, check=True, timeout=90)
            run = subprocess.run([str(exe), "candidate"], capture_output=True,
                                 text=True, timeout=15)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("PASS binary-only", run.stdout)
            self.assertIn("PASS compiler available", run.stdout)


if __name__ == "__main__":
    unittest.main()
