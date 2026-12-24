# SPDX-License-Identifier: MPL-2.0
"""The original NBT's display probe (launcher --display-probe) against a fake NVIDIA stack."""
import os
from pathlib import Path
import signal
import subprocess
import tempfile
import time
import unittest

ROOT = Path(__file__).resolve().parents[1]
BUILD = Path(os.environ.get("NBT_BUILD_DIR", ROOT / "build"))
LAUNCHER = BUILD / "launcher-host"
# The SDK's fake NVIDIA stack, the one its own display tests use.
FAKE = Path(os.environ.get("NBT_SDK_DIR", ROOT.parent / "sdk")) / "tests/fake_kd.c"
CLEAN = "live windows=0 surfaces=0 contexts=0 displays=0 locked=0"


class DisplayProbeTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.dir = tempfile.TemporaryDirectory()
        cls.libs = Path(cls.dir.name) / "lib"
        cls.libs.mkdir()
        built = subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(cls.libs / "libKD.so"),
                                str(FAKE)], capture_output=True, text=True, check=False)
        if built.returncode:
            raise RuntimeError(built.stderr)
        # One file under the three names: one library, one state, as dlopen sees it.
        for name in ("libEGL.so", "libGLESv2_CM.so"):
            (cls.libs / name).symlink_to("libKD.so")

    @classmethod
    def tearDownClass(cls):
        cls.dir.cleanup()

    def setUp(self):
        self.work = tempfile.TemporaryDirectory()
        self.root = Path(self.work.name)
        (self.root / "WAL").touch()
        self.log = self.root / "kd.log"
        self.wal = self.root / "wal.log"
        tool = self.root / "WalControl"
        tool.write_text('#!/bin/sh\necho "$@" >> "$NBT_FAKE_WAL_LOG"\n')
        tool.chmod(0o755)
        self.env = dict(os.environ, NBT_TEST_DISPLAY_LIBS=str(self.libs),
                        NBT_TEST_WAL_DEVICE=str(self.root / "WAL"),
                        NBT_TEST_WAL_CONTROL=str(tool), NBT_FAKE_KD_LOG=str(self.log),
                        NBT_FAKE_WAL_LOG=str(self.wal))

    def tearDown(self):
        self.work.cleanup()

    def probe(self, *args, timeout=20, **env):
        run = subprocess.run([str(LAUNCHER), "--display-probe", *args], env=dict(self.env, **env),
                             capture_output=True, text=True, timeout=timeout, check=False)
        return run.returncode, run.stdout.splitlines()

    def calls(self):
        return self.log.read_text().splitlines() if self.log.exists() else []

    def test_without_the_libraries_it_says_so(self):
        status, out = self.probe(NBT_TEST_DISPLAY_LIBS=str(self.root / "none"))
        self.assertEqual(status, 2)
        self.assertTrue(out[0].startswith("DISPLAY_PROBE 1 window=0 show=0 id=4752"), out)
        self.assertTrue(out[-1].startswith("RESULT UNAVAILABLE "), out)
        self.assertIn("libKD.so absent", out[-1])

    def test_wrong_options_are_refused(self):
        for args in (("--bogus",), ("--id", "12"), ("--gradient", "0"), ("--timeout",)):
            status, out = self.probe(*args)
            self.assertEqual(status, 64, args)
            self.assertEqual(len(out), 1, out)
            self.assertTrue(out[0].startswith("RESULT USAGE "), out)

    def test_describes_egl_without_a_window(self):
        status, out = self.probe()
        self.assertEqual(status, 0, out)
        self.assertEqual(out[1:5], ["KD init 0", "DESKTOP 1280x480", "EGL init 1.4",
                                    "EGL vendor Fake NVIDIA"])
        self.assertIn("EGL lock_surface yes", out)
        self.assertIn("CONFIG 1 rgba=5650 buffer=16 depth=0 stencil=0 samples=0 surface=0x84 "
                      "renderable=0x4 caveat=0x0 visual=0 window=1 lock=1 es2=1", out)
        self.assertIn("CONFIGS 2 window=2 lock=1", out)
        self.assertEqual(out[-2:], ["CLEANUP display ok", "RESULT OK"])
        calls = self.calls()
        self.assertEqual(calls[0], "kdInitializeNV")
        self.assertNotIn("kdCreateWindow", calls)
        self.assertFalse([c for c in calls if c.startswith("ERROR")], calls)
        self.assertEqual(calls[-1], CLEAN)

    def test_red_window_then_everything_undone(self):
        status, out = self.probe("--window", "--hold", "0", NBT_FAKE_KD_DESKTOP="800x480")
        self.assertEqual(status, 0, out)
        self.assertIn("DESKTOP 800x480", out)
        self.assertIn("WINDOW 4752 config=1 size=800x480 surface=800x480", out)
        self.assertTrue([line for line in out if line.startswith("RED glclear ")], out)
        self.assertEqual(out[-6:], ["HOLD 0 s", "CLEANUP surface ok", "CLEANUP context ok",
                                    "CLEANUP window ok", "CLEANUP display ok", "RESULT OK"])
        calls = self.calls()
        self.assertIn("kdSetWindowPropertycv 69 4752", calls)
        self.assertIn("kdSetWindowPropertyiv 66 800 480", calls)
        self.assertLess(calls.index("kdRealizeWindow"), calls.index("eglCreateWindowSurface"))
        self.assertIn("glClear 0x4000 current=1", calls)
        self.assertEqual(calls[-1], CLEAN)
        self.assertFalse(self.wal.exists(), "WAL untouched without --show")

    def test_red_through_the_lock_without_gles(self):
        status, out = self.probe("--window", "--hold", "0", NBT_FAKE_KD_NO_ES2="1")
        self.assertEqual(status, 0, out)
        self.assertTrue([line for line in out if line.startswith("RED lock ")], out)
        self.assertNotIn("CLEANUP context ok", out)
        self.assertIn("unlock pixel 0xf800", self.calls())
        self.assertEqual(self.calls()[-1], CLEAN)

    def test_a_refused_swap_tries_the_other_ways(self):
        """NBT_L15184A (issue #21): the only lockable config has no client API and
        its swap answers EGL_BAD_SURFACE. Each other way to show a frame leaves a
        line, in its own colour; the result stays the failure the menu has."""
        status, out = self.probe("--window", "--show", "--gradient", "5", NBT_FAKE_KD_L15184A="1")
        self.assertEqual(status, 1, out)
        self.assertEqual(out[-1], "RESULT FAILED red: swap (EGL error 0x300d)")
        self.assertEqual([line for line in out if line.startswith(("TRY ", "GL "))], [
            "TRY yellow, current without a context: current 0x3009, swap 0x300d",
            "TRY cyan, a GLES config's context: current 0x3009, swap 0x300d",
            "TRY green, single buffer: drawn, render buffer 0x0",
            "GL Fake Tegra", "GL fake", "GL fake", "GL shader compiler 0, binary formats 1",
            "TRY blue, GLES: current ok, swap ok"])
        self.assertEqual([line.split()[2] for line in out if line.startswith("WINDOW ")],
                         ["config=1", "config=1", "config=2"])
        calls = self.calls()
        self.assertEqual([c for c in calls if c.startswith("unlock pixel")],
                         ["unlock pixel 0xf800", "unlock pixel 0xffe0", "unlock pixel 0x7ff",
                          "unlock pixel 0x7e0"])
        self.assertIn("eglCreateWindowSurface single buffer", calls)
        self.assertFalse([c for c in calls if c.startswith("ERROR")], calls)
        self.assertEqual(calls[-1], CLEAN)
        self.assertEqual(self.wal.read_text().splitlines()[-2:],
                         ["4752 visible 0", "zorder 4752 4752"])

    def test_gradient_reports_its_pace(self):
        status, out = self.probe("--gradient", "1", NBT_FAKE_KD_SWAP_NEEDS_CURRENT="1")
        self.assertEqual(status, 0, out)
        line = [line for line in out if line.startswith("GRADIENT ")]
        self.assertEqual(len(line), 1, out)
        frames = int(line[0].split()[1])
        self.assertGreaterEqual(frames, 15, line)
        self.assertLessEqual(frames, 32, line)
        self.assertIn("(16-bit pixels)", line[0])
        calls = self.calls()
        self.assertFalse([c for c in calls if c.startswith("ERROR")], calls)
        self.assertGreaterEqual(len([c for c in calls if c.startswith("unlock pixel")]), 15)
        self.assertEqual(calls[-1], CLEAN)

    def test_gradient_needs_a_lockable_config(self):
        status, out = self.probe("--gradient", "1", "--config", "2")
        self.assertEqual(status, 1, out)
        self.assertEqual(out[-1], "RESULT FAILED config: no window config with lock surface")
        self.assertEqual(self.calls()[-1], CLEAN)

    def test_no_wal_server_no_window(self):
        status, out = self.probe("--window", NBT_TEST_WAL_DEVICE=str(self.root / "none"))
        self.assertEqual(status, 1, out)
        self.assertEqual(out[-1], "RESULT FAILED window: no WAL server (/dev/WAL)")
        self.assertNotIn("kdCreateWindow", self.calls())

    def test_show_puts_wal_back(self):
        status, out = self.probe("--show", "--id", "70000", "--hold", "0")
        self.assertEqual(status, 0, out)
        self.assertEqual(self.wal.read_text().splitlines(),
                         ["70000 visible 1", "zorder 70000 0", "70000 visible 0",
                          "zorder 70000 4464"])
        self.assertIn("WAL 70000 visible 0 -> 0", out)
        self.assertEqual(self.calls()[-1], CLEAN)

    def test_stopped_by_sigterm_cleans_up(self):
        child = subprocess.Popen([str(LAUNCHER), "--display-probe", "--show", "--hold", "30",
                                  "--timeout", "60"], env=self.env, stdout=subprocess.PIPE,
                                 text=True)
        try:
            for line in child.stdout:
                if line.startswith("RED "):
                    break
            time.sleep(0.2)
            child.send_signal(signal.SIGTERM)
            rest = child.stdout.read().splitlines()
            self.assertEqual(child.wait(timeout=10), 0)
        finally:
            child.kill()
            child.wait()
            child.stdout.close()
        self.assertEqual(rest[-1], "RESULT STOPPED", rest)
        self.assertNotIn("HOLD 30 s", rest)
        self.assertIn("CLEANUP window ok", rest)
        self.assertEqual(self.wal.read_text().splitlines()[-2:],
                         ["4752 visible 0", "zorder 4752 4752"])
        self.assertEqual(self.calls()[-1], CLEAN)

    def test_a_call_that_never_returns_ends_it(self):
        started = time.monotonic()
        status, out = self.probe("--window", "--timeout", "1", NBT_FAKE_KD_HANG="swap")
        self.assertEqual(status, 3, out)
        self.assertEqual(out[-1], "RESULT TIMEOUT a display call did not return")
        self.assertLess(time.monotonic() - started, 10)


if __name__ == "__main__":
    unittest.main()
