# SPDX-License-Identifier: MPL-2.0
import os
import fcntl
import re
from pathlib import Path
import select
import signal
import socket
import subprocess
import tempfile
import time
import unittest

from fake_hold import FakeHold
from test_layer_manager import fake_layer_manager


BUILD = Path(os.environ.get("NBT_BUILD_DIR", Path(__file__).resolve().parents[1] / "build"))
GUI = BUILD / "manager-gui-host"
LAUNCHER = BUILD / "launcher-host"


class ManagerGuiTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name) / "root"
        (self.root / "manager").mkdir(parents=True, mode=0o700)
        self.root.chmod(0o700)
        self.log = Path(self.tmp.name) / "screen.log"
        self.worker = Path(self.tmp.name) / "worker"
        self.worker.write_text('''#!/usr/bin/python3
import os, sys
fd = int(sys.argv[2])
root = sys.argv[4]
request = b""
while not request.endswith(b"\\n"):
    data = os.read(fd, 1)
    if not data:
        sys.exit(1)
    request += data
if request != b"HELLO 1\\n":
    sys.exit(1)
os.write(fd, b"HELLO\\t1\\n")
open(root + "/started", "w").close()
pending = b""
while True:
    data = os.read(fd, 1024)
    if not data:
        break
    pending += data
    while b"\\n" in pending:
        line, pending = pending.split(b"\\n", 1)
        if line == b"LIST":
            os.write(fd, b"APPS\\t0\\n")
        elif line == b"RUNNING status":
            os.write(fd, b"RUNNING\\t0\\n")
        elif line == b"SERVICES":
            os.write(fd, b"SERVICES\\t0\\n")
        elif line == b"PHONE STATUS":
            os.write(fd, b"PHONE\\tnone\\n")
        elif line == b"SETUP":
            os.write(fd, b"SETUP\\tcurrent\\n")
        elif line == b"STATUS":
            os.write(fd, b"STATUS\\t0\\t-\\t-\\t-\\t0\\t-\\tIdle\\n")
        else:
            sys.exit(1)
open(root + "/stopped", "w").close()
''')
        self.worker.chmod(0o700)
        # The plugin's hold: each GUI is told to show once it runs.
        self.hold = FakeHold(self.tmp.name).start()
        self.env = dict(os.environ, NBT_FAKE_SCREEN_LOG=str(self.log), **self.hold.env,
                        **fake_layer_manager(self.tmp.name, bound_after=1))
        self.processes = []

    def tearDown(self):
        self.hold.stop()
        for process in self.processes:
            if process.poll() is None:
                process.terminate()
            process.wait(timeout=10)
        self.tmp.cleanup()

    def start(self, worker=None, ignore_sigchld=False):
        process = subprocess.Popen([GUI, "--test-root", self.root, "--test-worker", worker or self.worker], env=self.env,
                                   preexec_fn=(lambda: signal.signal(signal.SIGCHLD, signal.SIG_IGN)) if ignore_sigchld else None)
        self.processes.append(process)
        return process

    def wait_for(self, predicate):
        deadline = time.monotonic() + 8
        while time.monotonic() < deadline:
            if predicate():
                return
            time.sleep(0.02)
        self.fail("timed out waiting for manager state")

    def test_single_instance_worker_and_cleanup(self):
        try:
            left, right = socket.socketpair()
        except PermissionError:
            self.skipTest("sandbox blocks local socket traffic")
        left.close()
        right.close()
        first = self.start(ignore_sigchld=True)
        self.wait_for(lambda: (self.root / "started").exists() and
                      self.log.exists() and self.log.read_text().count("post\n") >= 2)
        second = self.start()
        self.assertEqual(second.wait(timeout=4), 0)
        self.assertEqual(self.log.read_text().count("id 1290\n"), 1)
        first.send_signal(signal.SIGTERM)
        self.assertEqual(first.wait(timeout=10), 0)
        self.assertTrue((self.root / "stopped").exists())
        self.assertEqual(self.log.read_text().splitlines()[-2:], ["destroy-window", "destroy-context"])
        third = self.start()
        self.wait_for(lambda: self.log.read_text().count("id 1290\n") == 2)
        third.terminate()
        self.assertEqual(third.wait(timeout=10), 0)

    def test_controller_menu_key_closes_gui(self):
        try:
            left, right = socket.socketpair()
        except PermissionError:
            self.skipTest("sandbox blocks local socket traffic")
        left.close()
        right.close()
        import struct
        script = Path(self.tmp.name) / "controller"
        header = struct.pack("<IIIHHBBHB3xII", 0, 2, 0, 0x100, 0x5000, 0xE5, 3, 0xC47, 0xC, 0, 7)
        # Pressing a key nothing uses (COM), then MENU.
        # Keys reach the GUI once it is shown (iDrive held); before, they are iDrive's.
        script.write_text("WAIT 500\n" + "\n".join((header + bytes(k)).hex() for k in
                                                   ([0, 0, 0, 1, 0, 0, 0], [0] * 7, [1, 0, 0, 0, 0, 0, 0])) + "\n")
        env = dict(self.env, NBT_TEST_INPUT_LIBRARY=str(BUILD / "libfake_dsi.so"),
                   NBT_FAKE_DSI_SCRIPT=str(script), NBT_FAKE_DSI_LOG=str(Path(self.tmp.name) / "dsi.log"))
        started = time.monotonic()
        process = subprocess.Popen([GUI, "--test-root", self.root, "--test-worker", self.worker], env=env)
        self.processes.append(process)
        self.assertEqual(process.wait(timeout=10), 0)
        self.assertLess(time.monotonic() - started, 8)
        self.assertTrue((self.root / "stopped").exists())
        self.assertEqual(self.log.read_text().splitlines()[-2:], ["destroy-window", "destroy-context"])

    def test_plugin_signal_steps_aside(self):
        try:
            left, right = socket.socketpair()
        except PermissionError:
            self.skipTest("sandbox blocks local socket traffic")
        left.close()
        right.close()
        self.hold.stop()  # this test is the plugin
        debug = self.root / "manager" / "debug.log"
        debug.write_text("")
        debug.chmod(0o600)
        signal_file = self.hold.signal
        # Written before the GUI started: stale, ignored.
        signal_file.write_text("5 aside\n")
        process = subprocess.Popen([GUI, "--test-root", self.root, "--test-worker", self.worker], env=self.env)
        self.processes.append(process)
        self.wait_for(lambda: (self.root / "started").exists() and self.hold.liveness.exists() and
                      self.log.exists() and "post\n" in self.log.read_text())
        time.sleep(0.5)
        self.assertIsNone(process.poll())
        self.assertIn("shown once iDrive holds its focus", debug.read_text())
        self.assertNotIn("iDrive signal", debug.read_text())
        # iDrive is held: the window is shown.
        signal_file.write_text("6 show\n")
        self.wait_for(lambda: "iDrive signal show" in debug.read_text())
        signal_file.write_text("7 pause\n")
        self.wait_for(lambda: "iDrive signal pause" in debug.read_text())
        self.assertIsNone(process.poll())
        self.assertFalse((self.root / "stopped").exists())
        signal_file.write_text("8 show\n")
        self.wait_for(lambda: debug.read_text().count("iDrive signal show") == 2)
        # The phone asks for the manager while it is shown with no application
        # in front: nothing changes, and it is no "aside".
        signal_file.write_text("9 front\n")
        self.wait_for(lambda: "iDrive signal front (the phone)" in debug.read_text())
        time.sleep(0.3)
        self.assertIsNone(process.poll())
        # Malformed or older signals change nothing.
        signal_file.write_text("x aside\n")
        time.sleep(0.3)
        signal_file.write_text("4 aside\n")
        time.sleep(0.3)
        self.assertIsNone(process.poll())
        # iDrive left the manager's focus state: with no installation running,
        # the GUI closes and its window is cleaned up.
        signal_file.write_text("10 aside\n")
        self.assertEqual(process.wait(timeout=5), 0)
        self.assertTrue((self.root / "stopped").exists())
        self.assertEqual(self.log.read_text().splitlines()[-2:], ["destroy-window", "destroy-context"])

    def run_with_controller(self, config, presses):
        import struct
        script = Path(self.tmp.name) / "controller"
        header = struct.pack("<IIIHHBBHB3xII", 0, 2, 0, 0x100, 0x5000, 0xE5, 3, 0xC47, 0xC, 0, 7)
        script.write_text("WAIT 500\n" + "\n".join((header + bytes(k)).hex() for k in presses) + "\n")
        conf = self.root / "manager" / "controller.conf"
        if config is not None:
            conf.write_text(config)
            conf.chmod(0o600)
        dsi_log = Path(self.tmp.name) / "dsi.log"
        env = dict(self.env, NBT_TEST_INPUT_LIBRARY=str(BUILD / "libfake_dsi.so"),
                   NBT_FAKE_DSI_SCRIPT=str(script), NBT_FAKE_DSI_LOG=str(dsi_log))
        process = subprocess.Popen([GUI, "--test-root", self.root, "--test-worker", self.worker], env=env)
        self.processes.append(process)
        return process, dsi_log

    def test_redraws_follow_the_knob_at_up_to_30_frames_per_second(self):
        # 30 fps: the loop comes round at least every 33 ms and draws a changed
        # view at most once per 33 ms. A burst of knob detents is drawn as it
        # comes, capped, and its end is on screen promptly.
        import struct
        try:
            left, right = socket.socketpair()
        except PermissionError:
            self.skipTest("sandbox blocks local socket traffic")
        left.close()
        right.close()
        debug = self.root / "manager" / "debug.log"
        debug.write_text("")
        debug.chmod(0o600)

        def rotary(position):
            header = struct.pack("<IIIHHBBHB3xII", 0, 2, 0, 0x100, 0x5000, 0xE5, 3, 0xC46, 0xC, 0, 8)
            return (header + bytes([1, position >> 8, position & 0xFF, 0, 0, 0, 0, 0xFF])).hex()

        script = Path(self.tmp.name) / "controller"
        # Down and up again, 15 detents each way, with no pause between them.
        positions = [100] + list(range(101, 116)) + list(range(114, 99, -1))
        script.write_text("WAIT 800\n" + "\n".join(rotary(p) for p in positions) + "\n")
        posts = Path(self.tmp.name) / "posts.log"
        env = dict(self.env, NBT_TEST_INPUT_LIBRARY=str(BUILD / "libfake_dsi.so"),
                   NBT_FAKE_DSI_SCRIPT=str(script), NBT_FAKE_DSI_LOG=str(Path(self.tmp.name) / "dsi.log"),
                   NBT_FAKE_SCREEN_TIME_LOG=str(posts))
        # Enough rows for every detent to move focus: clamped detents at the
        # top would correctly produce no redraw and invalidate the end check.
        worker = Path(self.tmp.name) / "worker-apps"
        apps = "\\t".join("app%02d" % i for i in range(16))
        listing = self.worker.read_text()
        self.assertIn('b"APPS\\t0\\n"', listing)
        worker.write_text(listing.replace('b"APPS\\t0\\n"', 'b"APPS\\t16\\t%s\\n"' % apps))
        worker.chmod(0o700)
        process = subprocess.Popen([GUI, "--test-root", self.root, "--test-worker", worker], env=env)
        self.processes.append(process)
        self.wait_for(lambda: len(re.findall(r" input (?:up|down)\n", debug.read_text())) >= 30)
        time.sleep(0.3)
        process.send_signal(signal.SIGTERM)
        self.assertEqual(process.wait(timeout=10), 0)
        inputs = [float(line.split()[0]) for line in debug.read_text().splitlines()
                  if re.search(r" input (?:up|down)$", line)]
        self.assertGreaterEqual(len(inputs), 30)
        frames = [float(t) for t in posts.read_text().split() if float(t) >= inputs[0]]
        self.assertGreaterEqual(len(frames), 2, frames)
        # The burst's frames: up to the first one that shows its end (later
        # ones are the menu's own, a second apart).
        after = [t for t in frames if t >= inputs[-1]]
        self.assertTrue(after, frames)
        burst = [t for t in frames if t <= after[0]]
        gaps = [b - a for a, b in zip(burst, burst[1:])]
        self.assertTrue(all(gap >= 0.030 for gap in gaps), gaps)  # at most 30 redraws a second
        self.assertLessEqual(burst[0] - inputs[0], 0.050)        # the first detent within a frame
        self.assertLessEqual(after[0] - inputs[-1], 0.050)       # and the last one
        self.assertLessEqual(len(burst), (burst[-1] - inputs[0]) / 0.033 + 2)

    def registered_instances(self, dsi_log):
        import struct
        for line in dsi_log.read_text().splitlines():
            if line.startswith("REQUEST 1 "):
                payload = bytes.fromhex(line.split()[2])
                count = struct.unpack_from("<I", payload, 4)[0]
                return [key & 0xFF for key in struct.unpack_from("<%dH" % count, payload, 8)]
        return None

    def test_controller_config_sets_instances_and_key_slots(self):
        try:
            left, right = socket.socketpair()
        except PermissionError:
            self.skipTest("sandbox blocks local socket traffic")
        left.close()
        right.close()
        # MENU moved to slot 2 (OPTION is then slot 0): slot 1 does nothing.
        process, dsi_log = self.run_with_controller(
            "NBTCTL1\n# bench car\nknob_menu_slot=2\nknob_back_slot=5\ninstances=03,01,12\n",
            ([0, 1, 0, 0, 0, 0, 0], [0] * 7))
        time.sleep(2)
        self.assertIsNone(process.poll())
        self.assertEqual(self.registered_instances(dsi_log), [0x03, 0x01, 0x12])
        process.terminate()
        self.assertEqual(process.wait(timeout=10), 0)
        process, dsi_log = self.run_with_controller(None, ([0, 0, 1, 0, 0, 0, 0],))
        self.assertEqual(process.wait(timeout=10), 0)

    def test_invalid_controller_config_uses_defaults(self):
        try:
            left, right = socket.socketpair()
        except PermissionError:
            self.skipTest("sandbox blocks local socket traffic")
        left.close()
        right.close()
        process, dsi_log = self.run_with_controller("NBTCTL1\nknob_menu_slot=9\n", ([1, 0, 0, 0, 0, 0, 0],))
        self.assertEqual(process.wait(timeout=10), 0)  # slot 0 is MENU again
        self.assertEqual(self.registered_instances(dsi_log), [0x01, 0x02, 0x03, 0x05, 0x10, 0x12, 0x14])

    def test_language_from_setting_and_idrive(self):
        # Automatic shows iDrive's language, from the plugin's record; a
        # chosen language wins; a language the manager lacks shows English.
        try:
            left, right = socket.socketpair()
        except PermissionError:
            self.skipTest("sandbox blocks local socket traffic")
        left.close()
        right.close()
        debug = self.root / "manager" / "debug.log"
        debug.write_text("")
        debug.chmod(0o600)
        record = Path(self.tmp.name) / "car-language"
        self.env["NBT_TEST_CAR_LANGUAGE"] = str(record)

        def shown(value, expected):
            descriptor = os.open(record, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
            os.write(descriptor, b"NBTLANG1\nvalue=%d\n" % value)
            os.close(descriptor)
            process = self.start()
            self.wait_for(lambda: expected in debug.read_text())
            process.terminate()
            self.assertEqual(process.wait(timeout=10), 0)

        shown(13, "language auto, iDrive 13, shown ja")
        shown(7, "language auto, iDrive 7, shown en")  # Dutch
        language = self.root / "manager" / "language"
        language.write_text("fr\n")
        language.chmod(0o600)
        shown(13, "language fr, iDrive 13, shown fr")
        language.write_text("nl\n")
        shown(1, "language auto, iDrive 1, shown de")

    def requests(self, dsi_log, number):
        return [line.split()[2] for line in dsi_log.read_text().splitlines()
                if line.startswith("REQUEST %x " % number)]

    def test_controller_release_on_exit(self):
        try:
            left, right = socket.socketpair()
        except PermissionError:
            self.skipTest("sandbox blocks local socket traffic")
        left.close()
        right.close()
        debug = self.root / "manager" / "debug.log"
        debug.write_text("")
        debug.chmod(0o600)
        # Off by default: closing with MENU sends no request 0x5.
        process, dsi_log = self.run_with_controller(None, ([1, 0, 0, 0, 0, 0, 0],))
        self.assertEqual(process.wait(timeout=10), 0)
        self.assertEqual(len(self.requests(dsi_log, 1)), 1)
        self.assertEqual(self.requests(dsi_log, 5), [])
        self.assertNotIn("controller release", debug.read_text())
        dsi_log.unlink()
        debug.write_text("")
        # With release=1 the same instances are unregistered once, after which
        # no input is delivered.
        process, dsi_log = self.run_with_controller("NBTCTL1\nrelease=1\ninstances=03,01,12\n",
                                                    ([1, 0, 0, 0, 0, 0, 0],))
        self.assertEqual(process.wait(timeout=10), 0)
        registered = self.requests(dsi_log, 1)
        self.assertEqual(len(registered), 1)
        self.assertEqual(self.requests(dsi_log, 5), registered)
        self.assertEqual(self.registered_instances(dsi_log), [0x03, 0x01, 0x12])
        text = debug.read_text()
        self.assertIn("MOST controls released", text)
        self.assertIn("controller release done", text)
        self.assertLess(text.index("controller release done"), text.index("exit (closed by the user)"))
        # SIGTERM releases too.
        dsi_log.unlink()
        process, dsi_log = self.run_with_controller(None, ([0] * 7,))
        self.wait_for(lambda: dsi_log.exists() and "DONE" in dsi_log.read_text())
        process.terminate()
        self.assertEqual(process.wait(timeout=10), 0)
        self.assertEqual(len(self.requests(dsi_log, 5)), 1)

    def test_debug_log_records_startup_controller_and_exit(self):
        try:
            left, right = socket.socketpair()
        except PermissionError:
            self.skipTest("sandbox blocks local socket traffic")
        left.close()
        right.close()
        debug = self.root / "manager" / "debug.log"
        debug.write_text("")
        debug.chmod(0o600)
        # An unused key (slot 3), then MENU (slot 0) with an invalid config.
        process, _ = self.run_with_controller("NBTCTL1\nknob_menu_slot=9\n",
                                              ([0, 0, 0, 1, 0, 0, 0], [0] * 7, [1, 0, 0, 0, 0, 0, 0]))
        self.assertEqual(process.wait(timeout=10), 0)
        lines = debug.read_text().splitlines()
        self.assertTrue(all(re.fullmatch(r"\d+\.\d{3} gui\[\d+\] .+", line) for line in lines), lines)
        text = "\n".join(line.split("] ", 1)[1] for line in lines)
        for expected in ("start slot -1", "worker connected", "controller config invalid; defaults",
                         "controller input started", "MOST attached; registering client",
                         "controls registered for 7 instances", "input menu",
                         "exit (closed by the user), status 0"):
            self.assertIn(expected, text)
        self.assertLess(text.index("controller input started"), text.index("input menu"))
        self.assertNotIn("capture: no shim on this unit", text)  # NBT EVO watches its shim

    def test_debug_log_is_off_without_the_file(self):
        try:
            left, right = socket.socketpair()
        except PermissionError:
            self.skipTest("sandbox blocks local socket traffic")
        left.close()
        right.close()
        process, _ = self.run_with_controller(None, ([1, 0, 0, 0, 0, 0, 0],))
        self.assertEqual(process.wait(timeout=10), 0)
        # app-hints: the list's openings, counted (app_hint.hpp)
        self.assertEqual(sorted(p.name for p in (self.root / "manager").iterdir()),
                         ["app-hints", "gui.lock"])
        self.assertEqual((self.root / "manager" / "app-hints").read_text(), "1\n")

    def test_unavailable_worker_ends_the_gui_and_cleans_up_the_window(self):
        process = self.start("/nonexistent/worker")
        self.assertEqual(process.wait(timeout=10), 1)
        self.assertIn("post\n", self.log.read_text())
        self.assertIn("destroy-window\n", self.log.read_text())
        # The crash record names the failed step (crash-intake #32)
        self.assertEqual((self.root / "gui-stage").read_text(),
                         f"{process.pid} closing.done (start.worker)\n")

    def test_lock_symlink_is_rejected(self):
        victim = Path(self.tmp.name) / "victim"
        victim.write_text("unchanged")
        (self.root / "manager/gui.lock").symlink_to(victim)
        process = self.start()
        self.assertNotEqual(process.wait(timeout=4), 0)
        self.assertEqual(victim.read_text(), "unchanged")
        self.assertFalse(self.log.exists())
        self.assertEqual((self.root / "gui-stage").read_text(),
                         f"{process.pid} closing.done (main.lock)\n")

    def test_launcher_arguments_and_missing_gui(self):
        self.assertEqual(subprocess.run([LAUNCHER]).returncode, 2)
        self.assertEqual(subprocess.run([LAUNCHER, "--unknown"]).returncode, 2)
        self.assertNotEqual(subprocess.run([LAUNCHER, "--open"]).returncode, 0)

    def test_supervised_gui_has_worker_heartbeats_and_a_lifetime_lease(self):
        try:
            left, right = socket.socketpair()
        except PermissionError:
            self.skipTest("sandbox blocks local socket traffic")
        left.close()
        right.close()
        lease = os.open(self.root / "lease", os.O_CREAT | os.O_RDWR, 0o600)
        reader, writer = os.pipe()
        try:
            process = subprocess.Popen([GUI, "--test-root", self.root, "--test-worker", self.worker,
                                        "--ready-fd", str(writer), "--lease-fd", str(lease)],
                                       pass_fds=(writer, lease), env=self.env)
            self.processes.append(process)
            os.close(writer)
            writer = -1
            beats = []
            for _ in range(8):
                self.assertTrue(select.select([reader], [], [], 8)[0])
                self.assertEqual(os.read(reader, 1), b"R")
                beats.append(time.monotonic())
            # A display call may hang for 2 s before the GUI ends by itself, and the launcher ends a
            # GUI silent for 3 s: the last beat before such a call is never a whole second old.
            gaps = sorted(b - a for a, b in zip(beats, beats[1:]))
            self.assertLess(gaps[len(gaps) // 2], 0.9)
            with self.assertRaises(BlockingIOError):
                fcntl.lockf(lease, fcntl.LOCK_EX | fcntl.LOCK_NB)
            os.close(reader)
            reader = -1
            self.assertNotEqual(process.wait(timeout=10), 0)
            self.assertTrue((self.root / "stopped").exists())
            fcntl.lockf(lease, fcntl.LOCK_EX | fcntl.LOCK_NB)
        finally:
            for fd in (reader, writer, lease):
                if fd >= 0:
                    os.close(fd)

    def handover_gui(self, last_signal):
        """A supervised GUI started right after one that ended for a manager
        update (NBT_MANAGER_HANDOVER), the plugin's last signal already there."""
        self.hold.stop()  # this test is the plugin
        debug = self.root / "manager" / "debug.log"
        debug.write_text("")
        debug.chmod(0o600)
        self.hold.signal.write_text(f"5 {last_signal}\n")
        lease = os.open(self.root / "lease", os.O_CREAT | os.O_RDWR, 0o600)
        reader, writer = os.pipe()
        self.addCleanup(os.close, lease)
        self.addCleanup(os.close, reader)
        process = subprocess.Popen([GUI, "--test-root", self.root, "--test-worker", self.worker,
                                    "--ready-fd", str(writer), "--lease-fd", str(lease)],
                                   pass_fds=(writer, lease), env=dict(self.env, NBT_MANAGER_HANDOVER="1"))
        self.processes.append(process)
        os.close(writer)
        self.assertTrue(select.select([reader], [], [], 8)[0])
        self.wait_for(lambda: (self.root / "started").exists() and "post\n" in self.log.read_text())
        time.sleep(0.3)
        return process, debug.read_text()

    def test_gui_after_an_update_shows_at_once_while_idrive_is_held(self):
        try:
            left, right = socket.socketpair()
        except PermissionError:
            self.skipTest("sandbox blocks local socket traffic")
        left.close()
        right.close()
        process, log = self.handover_gui("show")
        self.assertIn("started after the manager update; shown at once", log)
        self.assertEqual(int(self.hold.liveness.read_text().split()[0]), process.pid)
        # The GUI holds byte 0 of gui.lock only: the launcher's byte 1 is free.
        lock = os.open(self.root / "manager" / "gui.lock", os.O_RDWR)
        try:
            fcntl.lockf(lock, fcntl.LOCK_EX | fcntl.LOCK_NB, 1, 1)
            with self.assertRaises(OSError):
                fcntl.lockf(lock, fcntl.LOCK_EX | fcntl.LOCK_NB, 1, 0)
        finally:
            os.close(lock)

    def test_gui_after_an_update_stays_hidden_when_idrive_stepped_aside(self):
        try:
            left, right = socket.socketpair()
        except PermissionError:
            self.skipTest("sandbox blocks local socket traffic")
        left.close()
        right.close()
        process, log = self.handover_gui("aside")
        self.assertIsNone(process.poll())
        self.assertNotIn("shown at once", log)
        self.assertIn("shown once iDrive holds its focus", log)

    def update_wait(self, told_after):
        """Seconds the GUI shows an approved update of itself before it ends for it
        (status 3), its phone told `told_after` seconds into the wait, or never."""
        import struct
        digest = "a" * 64
        script = self.worker.read_text()
        script = script.replace('pending = b""\n', 'pending = b""\nstep = 0\n', 1)
        script = script.replace('''            os.write(fd, b"STATUS\\t0\\t-\\t-\\t-\\t0\\t-\\tIdle\\n")
''', '''            os.write(fd, b"STATUS\\t4\\tmanager\\tv3\\t-\\t0\\t-\\tNBT Manager v3 starts in a moment\\n" if step == 2 else
                     b"STATUS\\t2\\tmanager\\tv2\\tv3\\t3\\t%s\\tPackage verified; approve in iDrive\\n")
        elif line == b"PROGRESS":
            os.write(fd, b"PROGRESS\\t0\\t0\\n")
        elif line.startswith(b"APPROVE "):
            step = 2
            os.write(fd, b"OK installing\\n")
''' % digest)
        self.worker.write_text(script)
        debug = self.root / "manager" / "debug.log"
        debug.write_text("")
        debug.chmod(0o600)
        told = Path(self.tmp.name) / "told"
        lease = os.open(self.root / "lease", os.O_CREAT | os.O_RDWR, 0o600)
        reader, writer = os.pipe()
        self.addCleanup(os.close, lease)
        self.addCleanup(os.close, reader)
        controller = Path(self.tmp.name) / "controller"
        # On the review, once it shows: the knob to Install, and a push.
        header = struct.pack("<IIIHHBBHB3xII", 0, 2, 0, 0x100, 0x5000, 0xE5, 3, 0xC46, 0xC, 0, 8)
        controller.write_text("WAIT 3000\n" + "\n".join(
            (header + bytes([1, 0, position, push, 0, 0, 0, 0xFF])).hex()
            for position, push in ((100, 0), (99, 0), (99, 1), (99, 0))) + "\n")
        process = subprocess.Popen([GUI, "--test-root", self.root, "--test-worker", self.worker,
                                    "--ready-fd", str(writer), "--lease-fd", str(lease)],
                                   pass_fds=(writer, lease),
                                   env=dict(self.env, NBT_TEST_UPDATE_TOLD=str(told),
                                            NBT_TEST_INPUT_LIBRARY=str(BUILD / "libfake_dsi.so"),
                                            NBT_FAKE_DSI_SCRIPT=str(controller),
                                            NBT_FAKE_DSI_LOG=str(Path(self.tmp.name) / "dsi.log")))
        self.processes.append(process)
        os.close(writer)
        self.wait_for(lambda: "-> restarting" in debug.read_text())
        started = time.monotonic()
        if told_after is not None:
            time.sleep(told_after)
            told.write_text("1")
            told.chmod(0o600)
        self.assertEqual(process.wait(timeout=10), 3)
        return time.monotonic() - started, debug.read_text()

    def test_an_approved_update_waits_until_its_phone_knows(self):
        waited, log = self.update_wait(told_after=0.2)
        self.assertGreater(waited, 0.8)  # the dialog can be read
        self.assertLess(waited, 2.3)
        self.assertIn("the phone knows the update starts", log)
        self.assertIn("the manager update starts", log)

    def test_an_approved_update_starts_without_word_from_its_phone(self):
        waited, log = self.update_wait(told_after=None)
        self.assertGreater(waited, 2.5)
        self.assertLess(waited, 5)
        self.assertNotIn("the phone knows", log)

    @staticmethod
    def touch_datagrams(x, y, state, first, split=(2, 5, 5)):
        """One touch message (one finger) as a 1440x540 unit sends it: 12
        records over three datagrams (docs/head-unit-interfaces.md)."""
        stream = bytearray(32)
        stream[0], stream[1] = 0x40, 1
        stream[2:8] = bytes([x >> 8, x & 255, y >> 8, y & 255, 9, state << 4])
        out, record = [], 0
        for records in split:
            body = bytearray()
            for _ in range(records):
                kind = 0xC5 if record == 0 else 0xC3 if record == 11 else 0xC1
                data = stream[4 * (record - 4):4 * (record - 3)] if record >= 4 else bytes(4)
                body += bytes([0, kind, 0x40, (first + record) & 255]) + data
                record += 1
            out.append(bytes([0xB0, 0x04, 0x80, 0x02]) + (8 + len(body)).to_bytes(4, "big")
                       + bytes(8) + bytes(body))
        return out

    def test_touch_taps_choose_and_a_swipe_goes_back(self):
        """The header cog opens Settings on a tap. A swipe to the right is
        BACK, and the touch port is released when the Manager closes."""
        try:
            left, right = socket.socketpair()
        except PermissionError:
            self.skipTest("sandbox blocks local socket traffic")
        left.close()
        right.close()
        probe = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        probe.bind(("127.0.0.1", 0))
        port = probe.getsockname()[1]
        probe.close()
        debug = self.root / "manager" / "debug.log"
        debug.write_text("")
        debug.chmod(0o600)
        sender = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.addCleanup(sender.close)
        self.sequence = 0

        def touch(x, y, state):
            for datagram in self.touch_datagrams(x, y, state, self.sequence):
                sender.sendto(datagram, ("127.0.0.1", port))
            self.sequence += 12
            time.sleep(0.03)

        def shown():
            process = subprocess.Popen([GUI, "--test-root", self.root, "--test-worker", self.worker],
                                       env=dict(self.env, NBT_TEST_TOUCH_PORT=str(port)))
            self.processes.append(process)
            self.wait_for(lambda: debug.read_text().count("touch: taken while the manager is shown")
                          == len(self.processes))
            self.wait_for(lambda: debug.read_text().count("screen loading -> apps")
                          == len(self.processes))
            return process

        # The cog is in the top-right of the 1440x540 panel. The test worker
        # has no settings, so this tap closes the GUI on the worker error.
        first = shown()
        for _ in range(12):
            touch(1400, 40, 1)
            touch(1400, 40, 3)
            time.sleep(0.1)
            if "worker request SETTINGS failed" in debug.read_text():
                break
        self.wait_for(lambda: "worker request SETTINGS failed" in debug.read_text())
        self.assertIn("touch: tap, item 1", debug.read_text())
        first.wait(timeout=5)
        (self.root / "started").unlink()
        # A drag moves the focus and is no tap; a swipe to the right is BACK,
        # which closes the manager from its menu; its socket goes with it.
        second = shown()
        taps = debug.read_text().count("touch: tap")
        touch(300, 400, 1)
        touch(300, 200, 2)
        touch(300, 200, 3)
        for x in (100, 300, 520):
            touch(x, 300, 1 if x == 100 else 2)
        touch(520, 300, 3)
        self.wait_for(lambda: "touch: swipe, back" in debug.read_text())
        self.assertEqual(second.wait(timeout=5), 0)
        self.assertEqual(debug.read_text().count("touch: tap"), taps)
        self.assertIn("exit (closed by the user), status 0", debug.read_text())
        again = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.addCleanup(again.close)
        again.bind(("127.0.0.1", port))

    def test_supervised_gui_rejects_invalid_descriptors(self):
        result = subprocess.run([GUI, "--ready-fd", "3", "--lease-fd", "3"], env=self.env)
        self.assertEqual(result.returncode, 2)

    def test_supervised_gui_does_not_report_ready_when_worker_fails(self):
        # A worker that says nothing: one that answers, `ERR list` too, is alive
        # (test_gui_keeps_a_worker_whose_answer_it_cannot_read).
        try:
            left, right = socket.socketpair()
        except PermissionError:
            self.skipTest("sandbox blocks local socket traffic")
        left.close()
        right.close()
        bad_worker = Path(self.tmp.name) / "bad-worker"
        bad_worker.write_text('''#!/usr/bin/python3
import os, time
fd = 3
while os.read(fd, 1) != b"\\n":
    pass
os.write(fd, b"HELLO\\t1\\n")
while os.read(fd, 1) != b"\\n":
    pass
time.sleep(30)
''')
        bad_worker.chmod(0o700)
        lease = os.open(self.root / "lease", os.O_CREAT | os.O_RDWR, 0o600)
        reader, writer = os.pipe()
        try:
            process = subprocess.Popen([GUI, "--test-root", self.root, "--test-worker", bad_worker,
                                        "--ready-fd", str(writer), "--lease-fd", str(lease)],
                                       pass_fds=(writer, lease), env=self.env)
            self.processes.append(process)
            os.close(writer)
            writer = -1
            self.assertTrue(select.select([reader], [], [], 13)[0])
            self.assertEqual(os.read(reader, 1), b"")
            self.assertNotEqual(process.wait(timeout=10), 0)
        finally:
            for fd in (reader, writer, lease):
                if fd >= 0:
                    os.close(fd)

    def scripted_worker(self, request, reply, first=1, count=0):
        """A worker that answers `reply` to `request`, from its `first` one on, `count`
        times (0: always), and everything else as a healthy one; silent once
        <root>/silent exists. Its requests are kept in <root>/requests."""
        worker = Path(self.tmp.name) / "scripted-worker"
        worker.write_text('''#!/usr/bin/python3
import os, sys, time
fd, root = int(sys.argv[2]), sys.argv[4]
REQUEST, REPLY, FIRST, COUNT = %r, %r, %d, %d
GOOD = {b"LIST": b"APPS\\t0", b"RUNNING status": b"RUNNING\\t0", b"SERVICES": b"SERVICES\\t0",
        b"PHONE STATUS": b"PHONE\\tnone", b"SETUP": b"SETUP\\tcurrent",
        b"STATUS": b"STATUS\\t0\\t-\\t-\\t-\\t0\\t-\\tIdle"}
with open(root + "/starts", "a") as output:
    output.write(str(os.getpid()) + "\\n")
seen, pending = 0, b""
while True:
    data = os.read(fd, 1024)
    if not data:
        break
    pending += data
    while b"\\n" in pending:
        line, pending = pending.split(b"\\n", 1)
        with open(root + "/requests", "ab") as output:
            output.write(line + b"\\n")
        if os.path.exists(root + "/silent"):
            time.sleep(30)
        if line == b"HELLO 1":
            os.write(fd, b"HELLO\\t1\\n")
            continue
        if line == REQUEST:
            seen += 1
            if seen >= FIRST and (not COUNT or seen < FIRST + COUNT):
                os.write(fd, REPLY + b"\\n")
                continue
        if line not in GOOD:
            sys.exit(1)
        os.write(fd, GOOD[line] + b"\\n")
open(root + "/stopped", "w").close()
''' % (request, reply, first, count))
        worker.chmod(0o700)
        return worker

    def supervised(self, worker):
        """The GUI as the launcher starts it; (process, the heartbeat's reading end)."""
        lease = os.open(self.root / "lease", os.O_CREAT | os.O_RDWR, 0o600)
        reader, writer = os.pipe()
        self.addCleanup(os.close, lease)
        self.addCleanup(os.close, reader)
        process = subprocess.Popen([GUI, "--test-root", self.root, "--test-worker", worker,
                                    "--ready-fd", str(writer), "--lease-fd", str(lease)],
                                   pass_fds=(writer, lease), env=self.env)
        self.processes.append(process)
        os.close(writer)
        return process, reader

    def test_gui_keeps_a_worker_whose_answer_it_cannot_read(self):
        """NBTFoundry/manager#18: one `ERR list` to the first LIST and the GUI ended its
        worker, for the launcher to start both again to the same answer. A worker that
        answers is alive, whatever it says to what the GUI asks by itself; the menu shows
        what it can."""
        try:
            left, right = socket.socketpair()
        except PermissionError:
            self.skipTest("sandbox blocks local socket traffic")
        left.close()
        right.close()
        cases = (("the first LIST, the channel's", b"LIST", 1, 1, "screen loading -> apps"),
                 ("the menu's LIST", b"LIST", 2, 1, "screen loading -> error: Cannot list applications"),
                 ("every STATUS", b"STATUS", 1, 0, "screen loading -> apps"),
                 ("every PHONE STATUS", b"PHONE STATUS", 1, 0, "screen loading -> apps"))
        for what, request, first, count, shown in cases:
            for reply in (b"ERR x", b"garbage %% not a reply"):
                with self.subTest(request=what, reply=reply):
                    for name in ("starts", "requests", "stopped", "lease"):
                        (self.root / name).unlink(missing_ok=True)
                    debug = self.root / "manager" / "debug.log"
                    debug.write_text("")
                    debug.chmod(0o600)
                    process, reader = self.supervised(self.scripted_worker(request, reply, first, count))
                    beats, until = 0, time.monotonic() + 4.5
                    while time.monotonic() < until:  # never 3 s without one: the launcher's limit
                        self.assertTrue(select.select([reader], [], [], 3)[0], debug.read_text())
                        data = os.read(reader, 16)
                        self.assertTrue(data and set(data) == {ord("R")}, debug.read_text())
                        beats += len(data)
                    self.assertGreaterEqual(beats, 3)
                    self.assertIsNone(process.poll(), debug.read_text())
                    self.assertIn(shown, debug.read_text())
                    self.assertEqual(len((self.root / "starts").read_text().splitlines()), 1)
                    self.assertFalse((self.root / "stopped").exists())
                    asked = (self.root / "requests").read_bytes().splitlines()
                    self.assertGreaterEqual(asked.count(request), first + 1)  # and asked again
                    if count == 0:
                        self.assertIn("its reply not understood; the worker stays", debug.read_text())
                        self.assertIn(b"RUNNING status", asked[-8:])  # the menu's round goes on
                    process.terminate()
                    self.assertEqual(process.wait(timeout=10), 0)

    def test_gui_ends_with_a_worker_that_goes_silent(self):
        # ... while one that stops answering is still replaced: the GUI ends (status 1)
        # and the launcher starts both again.
        try:
            left, right = socket.socketpair()
        except PermissionError:
            self.skipTest("sandbox blocks local socket traffic")
        left.close()
        right.close()
        debug = self.root / "manager" / "debug.log"
        debug.write_text("")
        debug.chmod(0o600)
        process, reader = self.supervised(self.scripted_worker(b"none", b"-"))
        for _ in range(2):
            self.assertTrue(select.select([reader], [], [], 8)[0])
            self.assertEqual(os.read(reader, 1), b"R")
        (self.root / "silent").touch()
        began = time.monotonic()
        self.assertEqual(process.wait(timeout=22), 1)  # 15 s for an answer, and the beat before it
        self.assertGreater(time.monotonic() - began, 13)
        self.assertIn("exit (worker channel lost), status 1", debug.read_text())
        # The crash report names the request that had no answer, whichever was next.
        self.assertRegex((self.root / "gui-stage").read_text(),
                         rf"^{process.pid} closing\.done \([A-Z]{{4,9}}\.timeout\)\n$")

    def test_a_slow_disk_holds_up_neither_the_heartbeat_nor_the_knob(self):
        """crash-intake #79: the menu read its files on its own thread, and a disk that did not
        answer for 3 s cost it its heartbeat. Here each file takes 4 s: three applications and
        the settings, read one after the other; the plugin and the launcher see it alive
        throughout, a key is taken, and the names are there in the end."""
        try:
            left, right = socket.socketpair()
        except PermissionError:
            self.skipTest("sandbox blocks local socket traffic")
        left.close()
        right.close()
        for app in ("one", "two", "three"):
            assets = self.root / "apps" / app / "assets" / "nbt"
            assets.mkdir(parents=True, mode=0o700)
            (self.root / "state" / app).mkdir(parents=True, mode=0o700)
            for folder in (self.root / "apps", self.root / "apps" / app, assets.parent, self.root / "state"):
                folder.chmod(0o700)
            record = self.root / "state" / app / "installed"
            record.write_text("NBTSTATE1\nsequence=00000000000000000001\nhighwater=00000000000000000001\n"
                              "version=v1\nsha256=" + "0" * 64 + "\n")
            record.chmod(0o600)
            (assets / "name.txt").write_text(f"Application {app}\n")
            (assets / "name.txt").chmod(0o600)
        debug = self.root / "manager" / "debug.log"
        debug.write_text("")
        debug.chmod(0o600)
        self.env = dict(self.env, NBT_TEST_SLOW_FILES_MS="4000")
        process, reader = self.supervised(self.scripted_worker(
            b"LIST", b"APPS\t3\tone\ttwo\tthree"))
        gaps, last, until = [], None, time.monotonic() + 12
        while time.monotonic() < until:
            self.assertTrue(select.select([reader], [], [], 6)[0], debug.read_text())
            self.assertEqual(set(os.read(reader, 16)), {ord("R")}, debug.read_text())
            now = time.monotonic()
            gaps += [now - last] if last else []
            last = now
        self.assertLess(max(gaps), 2.0, debug.read_text())  # the launcher's limit: 3 s
        self.assertGreaterEqual(len(gaps), 8)
        self.assertIsNone(process.poll(), debug.read_text())
        self.assertIn("screen loading -> apps", debug.read_text())
        # Left at once, not after the files still being read.
        began = time.monotonic()
        process.terminate()
        self.assertEqual(process.wait(timeout=10), 0)
        self.assertLess(time.monotonic() - began, 2.5)

    def test_a_slow_disk_under_the_debug_log_does_not_hold_up_the_menu(self):
        """Simulator, 1 Jan 2027: with the log on, each of its lines was written by the thread
        that had something to say: the menu's, or the controller's. Here a line takes 2.5 s."""
        debug = self.root / "manager" / "debug.log"
        debug.write_text("")
        debug.chmod(0o600)
        self.env = dict(self.env, NBT_TEST_SLOW_LOG_MS="2500")
        process, reader = self.supervised(self.scripted_worker(b"none", b""))
        gaps, last, until = [], None, time.monotonic() + 10
        while time.monotonic() < until:
            self.assertTrue(select.select([reader], [], [], 6)[0], debug.read_text())
            self.assertEqual(set(os.read(reader, 16)), {ord("R")}, debug.read_text())
            now = time.monotonic()
            gaps += [now - last] if last else []
            last = now
        self.assertLess(max(gaps), 2.0, debug.read_text())  # the launcher's limit: 3 s
        self.assertGreaterEqual(len(gaps), 7)
        self.assertRegex(debug.read_text(), r"gui\[\d+\] start slot")
        began = time.monotonic()
        process.terminate()
        self.assertEqual(process.wait(timeout=10), 0)
        self.assertLess(time.monotonic() - began, 2.5)

    def slow_worker(self):
        """A worker that takes as long for its next LIST as the file "slow" says."""
        worker = Path(self.tmp.name) / "slow-worker"
        worker.write_text('''#!/usr/bin/python3
import os, sys, time
fd, root = int(sys.argv[2]), sys.argv[4]
while True:
    data = b""
    while not data.endswith(b"\\n"):
        byte = os.read(fd, 1)
        if not byte:
            sys.exit(0)
        data += byte
    if data == b"HELLO 1\\n":
        os.write(fd, b"HELLO\\t1\\n")
        continue
    if data == b"LIST\\n" and os.path.exists(root + "/slow"):
        seconds = float(open(root + "/slow").read())
        os.unlink(root + "/slow")
        time.sleep(seconds)
        open(root + "/slept", "w").close()
    os.write(fd, b"APPS\\t0\\n" if data == b"LIST\\n" else b"RUNNING\\t-\\n")
''')
        worker.chmod(0o700)
        return worker

    def test_a_worker_held_up_for_four_seconds_keeps_the_menu(self):
        # Simulator, 30 Dec 2026: 2 s without an answer to a LIST closed the menu.
        self.worker_held_up(4)

    def test_a_worker_held_up_by_its_disk_for_ten_seconds_keeps_the_menu(self):
        # Simulator, 1 Jan 2027: 5 s without an answer closed it (crash-intake #79).
        self.worker_held_up(10)

    def test_the_records_the_menu_looks_for_are_there(self):
        # Simulator, 1 Jan 2027: QNX asks the disk's driver for a /dev/shmem file that is missing,
        # three times a second for these two, and a slow disk held the menu up with it.
        records = [self.root / "shortcut", self.root / "selftest-start"]
        self.env = dict(self.env, NBT_TEST_SHORTCUT_RECORD=str(records[0]),
                        NBT_TEST_SELFTEST_START=str(records[1]))
        _, reader = self.supervised(self.scripted_worker(b"none", b""))
        for _ in range(3):  # empty records start nothing
            self.assertTrue(select.select([reader], [], [], 8)[0])
            self.assertEqual(os.read(reader, 1), b"R")
        for record in records:
            self.assertEqual((record.stat().st_size, record.stat().st_mode & 0o777), (0, 0o600))

    def test_a_lock_that_waits_for_the_disk_does_not_hold_up_the_menu(self):
        # Simulator, 1 Jan 2027: the disk that held up the worker held up the lock that says so
        # (gui.lock, for the launcher), and with it the menu and its heartbeat.
        # A slow disk is declared, for the short wait the car has.
        self.env = dict(self.env, NBT_TEST_SLOW_LOCK_MS="4000", NBT_TEST_SLOW_FILES_MS="0")
        self.worker_held_up(4)

    def worker_held_up(self, seconds):
        debug = self.root / "manager" / "debug.log"
        debug.write_text("")
        debug.chmod(0o600)
        process, reader = self.supervised(self.slow_worker())
        for _ in range(2):
            self.assertTrue(select.select([reader], [], [], 8)[0])
            self.assertEqual(os.read(reader, 1), b"R")
        slow = self.root / "slow.new"
        slow.write_text(str(seconds))
        slow.rename(self.root / "slow")
        until = time.monotonic() + seconds + 5
        while time.monotonic() < until:  # never 3 s without a beat: the launcher's limit
            self.assertTrue(select.select([reader], [], [], 3)[0], debug.read_text())
            self.assertTrue(os.read(reader, 16), debug.read_text())
        self.assertTrue((self.root / "slept").exists())
        self.assertIsNone(process.poll(), debug.read_text())
        self.assertNotIn("worker channel lost", debug.read_text())
        process.terminate()
        self.assertEqual(process.wait(timeout=10), 0)

    def test_the_crash_report_names_the_request_that_closed_the_menu(self):
        # crash-intake #36: "closing.done (run.worker)" was all a car's report said.
        try:
            left, right = socket.socketpair()
        except PermissionError:
            self.skipTest("sandbox blocks local socket traffic")
        left.close()
        right.close()
        debug = self.root / "manager" / "debug.log"
        debug.write_text("")
        debug.chmod(0o600)
        process, _ = self.supervised(self.scripted_worker(b"PHONE STATUS", b"PHONE\x01"))
        self.assertEqual(process.wait(timeout=12), 1)
        self.assertEqual((self.root / "gui-stage").read_text(),
                         f"{process.pid} closing.done (PHONE.garbled)\n")
        self.assertIn("restarts both (PHONE.garbled)", debug.read_text())

    def test_worker_death_ends_the_gui_without_a_respawn(self):
        # The launcher owns the worker: the GUI never starts another one. A lost
        # channel ends the GUI (status 1) so the launcher restarts both.
        debug = self.root / "manager" / "debug.log"
        debug.write_text("")
        debug.chmod(0o600)
        worker = Path(self.tmp.name) / "dying-worker"
        worker.write_text('''#!/usr/bin/python3
import os, sys
fd = int(sys.argv[2])
root = sys.argv[4]
with open(root + "/starts", "a") as output:
    output.write(str(os.getpid()) + "\\n")
request = b""
while not request.endswith(b"\\n"):
    request += os.read(fd, 1)
os.write(fd, b"HELLO\\t1\\n")
os._exit(0)
''')
        worker.chmod(0o700)
        process = self.start(worker)
        self.assertEqual(process.wait(timeout=10), 1)
        text = debug.read_text()
        self.assertIn("worker channel lost; closing so the launcher restarts both", text)
        self.assertIn("exit (worker channel lost), status 1", text)
        self.assertEqual(len((self.root / "starts").read_text().splitlines()), 1)
        self.assertEqual((self.root / "gui-stage").read_text(),
                         f"{process.pid} closing.done (LIST.ended)\n")

    def test_gui_liveness_heartbeat_and_crash_recovery_notice(self):
        process = self.start()
        liveness = self.hold.liveness
        self.wait_for(liveness.exists)
        first = liveness.read_text()
        self.assertEqual(int(first.split()[0]), process.pid)
        self.wait_for(lambda: liveness.read_text() != first)
        process.kill()
        self.assertEqual(process.wait(timeout=5), -signal.SIGKILL)
        self.assertTrue(liveness.exists())

        debug = self.root / "manager" / "debug.log"
        debug.write_text("")
        debug.chmod(0o600)
        marker = self.root / "manager" / "crash.gui"
        marker.write_text("crash component=gui\n")
        process = self.start()
        self.wait_for(lambda: "recovered from a fault" in debug.read_text())
        self.assertFalse(marker.exists())
        process.terminate()
        self.assertEqual(process.wait(timeout=10), 0)

    def test_gui_exits_promptly_while_worker_request_is_in_flight(self):
        try:
            left, right = socket.socketpair()
        except PermissionError:
            self.skipTest("sandbox blocks local socket traffic")
        left.close()
        right.close()
        probe = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        probe.bind(("127.0.0.1", 0))
        port = probe.getsockname()[1]
        probe.close()
        debug = self.root / "manager" / "debug.log"
        debug.write_text("")
        debug.chmod(0o600)
        sender = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.addCleanup(sender.close)
        seq = [0]

        def touch(x, y, state):
            for datagram in self.touch_datagrams(x, y, state, seq[0]):
                sender.sendto(datagram, ("127.0.0.1", port))
            seq[0] += 12
            time.sleep(0.03)

        slow_worker = Path(self.tmp.name) / "slow-worker"
        slow_worker.write_text('''#!/usr/bin/python3
import os, select, sys
fd = int(sys.argv[2])
root = sys.argv[4]
request = b""
while not request.endswith(b"\\n"):
    data = os.read(fd, 1)
    if not data:
        sys.exit(1)
    request += data
if request != b"HELLO 1\\n":
    sys.exit(1)
os.write(fd, b"HELLO\\t1\\n")
pending = b""
while True:
    data = os.read(fd, 1024)
    if not data:
        break
    pending += data
    while b"\\n" in pending:
        line, pending = pending.split(b"\\n", 1)
        if line == b"LIST":
            os.write(fd, b"APPS\\t0\\n")
        elif line == b"RUNNING status":
            os.write(fd, b"RUNNING\\t0\\n")
        elif line == b"SERVICES":
            os.write(fd, b"SERVICES\\t0\\n")
        elif line == b"PHONE STATUS":
            os.write(fd, b"PHONE\\tnone\\n")
        elif line == b"SETUP":
            os.write(fd, b"SETUP\\tcurrent\\n")
        elif line == b"STATUS":
            os.write(fd, b"STATUS\\t0\\t-\\t-\\t-\\t0\\t-\\tIdle\\n")
        elif line.startswith(b"SETTINGS "):
            open(root + "/slow-settings", "w").close()
            if select.select([fd], [], [], 10)[0]:
                os.read(fd, 1)
            sys.exit(0)
        else:
            sys.exit(1)
''')
        slow_worker.chmod(0o700)
        lease = os.open(self.root / "lease", os.O_CREAT | os.O_RDWR, 0o600)
        reader, writer = os.pipe()
        try:
            process = subprocess.Popen([GUI, "--test-root", self.root, "--test-worker", slow_worker,
                                        "--ready-fd", str(writer), "--lease-fd", str(lease)],
                                       pass_fds=(writer, lease),
                                       env=dict(self.env, NBT_TEST_TOUCH_PORT=str(port)))
            self.processes.append(process)
            os.close(writer)
            writer = -1
            self.assertTrue(select.select([reader], [], [], 8)[0])
            self.assertEqual(os.read(reader, 1), b"R")
            self.wait_for(lambda: "touch: taken while the manager is shown" in debug.read_text()
                          and "screen loading -> apps" in debug.read_text())
            for _ in range(20):
                touch(1400, 40, 1)
                touch(1400, 40, 3)
                time.sleep(0.05)
                if (self.root / "slow-settings").exists():
                    break
            self.assertTrue((self.root / "slow-settings").exists())
            started = time.monotonic()
            process.terminate()
            self.assertEqual(process.wait(timeout=4), 0)
            self.assertLess(time.monotonic() - started, 1.5)
            # A stop names the step it found the GUI in (crash-intake #46): waiting,
            # or one of the loop's short steps.
            self.assertRegex((self.root / "gui-stage").read_text(),
                             rf"^{process.pid} closing\.done \(run\.[a-z]+\)\n$")
        finally:
            for fd in (reader, writer, lease):
                if fd >= 0:
                    os.close(fd)


    def test_original_nbt_runs_without_a_window(self):
        try:
            left, right = socket.socketpair()
        except PermissionError:
            self.skipTest("sandbox blocks local socket traffic")
        left.close()
        right.close()
        debug = self.root / "manager" / "debug.log"
        debug.write_text("")
        debug.chmod(0o600)
        env = dict(self.env, NBT_TEST_PLATFORM="qnx6.5-x86")
        process = subprocess.Popen([GUI, "--test-root", self.root, "--test-worker", self.worker],
                                   env=env)
        self.processes.append(process)
        # No Screen on that unit: no window, yet up, told to show and still up.
        self.wait_for(lambda: (self.root / "started").exists() and
                      "no window on this unit yet" in debug.read_text())
        time.sleep(0.5)
        self.assertIsNone(process.poll())
        text = debug.read_text()
        self.assertEqual(text.count("no window: this unit's screen (qnx6.5-x86) is not used"), 1)
        self.assertIn("car screen: no window:", text)
        self.assertLessEqual(text.count("DSI library not loaded"), 1)
        # No capture shim there: no ring watched, never the "shim not loaded" note.
        self.assertEqual(text.count("capture: no shim on this unit"), 1)
        self.assertNotIn("capture: controller keys", text)
        self.assertFalse(self.log.exists(), "no Screen call")
        lm_log = Path(env["NBT_FAKE_LM_LOG"])
        self.assertFalse(lm_log.exists() and lm_log.read_text().strip(), "no LayerManager call")
        process.terminate()
        self.assertEqual(process.wait(timeout=10), 0)
        self.assertTrue((self.root / "stopped").exists())


if __name__ == "__main__":
    unittest.main()
