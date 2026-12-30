# SPDX-License-Identifier: MPL-2.0
"""The manager GUI on the panel: LayerManager surface 1290 in place of the
iDrive HMI (surface 256), an application's surface 1291 handed the panel by
the GUI, and the HMI put back only when the layer is ours."""
import errno
import json
import os
from pathlib import Path
import select
import signal
import socket
import struct
import subprocess
import tempfile
import time
import unittest

from fake_hold import FakeHold


BUILD = Path(os.environ.get("NBT_BUILD_DIR", Path(__file__).resolve().parents[1] / "build"))
GUI = BUILD / "manager-gui-host"
FAKE = Path(__file__).resolve().parent / "fake_layer_manager.py"
WORKER = '''#!/usr/bin/python3
import os, sys
fd = int(sys.argv[2])
pending = b""
while True:
    data = os.read(fd, 1024)
    if not data:
        break
    pending += data
    while b"\\n" in pending:
        line, pending = pending.split(b"\\n", 1)
        reply = {b"HELLO 1": b"HELLO\\t1\\n", b"LIST": b"APPS\\t0\\n", b"PHONE STATUS": b"PHONE\\tnone\\n", b"SETUP": b"SETUP\\tcurrent\\n", b"STATUS": b"STATUS\\t0\\t-\\t-\\t-\\t0\\t-\\tIdle\\n"}.get(line, b"RUNNING\\t0\\n")
        os.write(fd, reply)
'''


# A worker with one application "test" that START hands the panel to.
APP_WORKER = '''#!/usr/bin/python3
import os, sys
fd = int(sys.argv[2])
pending = b""
started = False
stopped_reply = False
while True:
    data = os.read(fd, 1024)
    if not data:
        break
    pending += data
    while b"\\n" in pending:
        line, pending = pending.split(b"\\n", 1)
        if line == b"START test":
            started = True
            stopped_reply = False
            reply = b"OK screen\\n"
        elif line in (b"STOP test", b"STOP test fault"):
            started = False
            stopped_reply = True
            if line == b"STOP test fault":
                open(sys.argv[0] + ".fault", "w").close()
            else:
                open(sys.argv[0] + ".stopped", "w").close()
            reply = b"OK\\n"
        elif line == b"HELLO 1":
            reply = b"HELLO\\t1\\n"
        elif line == b"LIST":
            reply = b"APPS\\t1\\ttest\\n"
        elif line == b"PHONE STATUS":
            reply = b"PHONE\\tnone\\n"
        elif line == b"SETUP":
            reply = b"SETUP\\tcurrent\\n"
        elif line == b"STATUS":
            msg = "Application stopped" if stopped_reply else "Idle"
            stopped_reply = False
            reply = b"STATUS\\t0\\t-\\t-\\t-\\t0\\t-\\t" + msg.encode() + b"\\n"
        elif line.startswith(b"RUNNING"):  # the test creates <worker>.ended once the app ends
            running = started and not os.path.exists(sys.argv[0] + ".ended")
            reply = b"RUNNING\\t1\\ttest\\n" if running else b"RUNNING\\t0\\n"
        else:
            reply = b"ERR invalid-command\\n"
        os.write(fd, reply)
'''


def push_script(path, wait_ms, extra_lines=()):
    """The fake DSI's controller script: a knob push and release after wait_ms."""
    header = struct.pack("<IIIHHBBHB3xII", 0, 2, 0, 0x100, 0x5000, 0xE5, 3, 0xC46, 0xC, 0, 5)
    lines = ["WAIT %d" % wait_ms, (header + bytes([0, 0, 0, 1, 0])).hex(), (header + bytes(5)).hex()]
    lines.extend(extra_lines)
    path.write_text("\n".join(lines) + "\n")
    return path


def fake_layer_manager(directory, bound_after=3):
    """Environment for the fake LayerManagerControl, with iDrive on the panel."""
    state = Path(directory) / "lm-state.json"
    state.write_text(json.dumps({"order": [256], "visible": {"256": 1}, "bound_after": bound_after}))
    return {"NBT_TEST_LAYER_MANAGER": str(FAKE), "NBT_FAKE_LM_STATE": str(state),
            "NBT_FAKE_LM_LOG": str(Path(directory) / "lm.log")}


class LayerManagerTests(unittest.TestCase):
    def setUp(self):
        try:
            left, right = socket.socketpair()
        except PermissionError:
            self.skipTest("sandbox blocks local socket traffic")
        left.close()
        right.close()
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name) / "root"
        (self.root / "manager").mkdir(parents=True, mode=0o700)
        self.root.chmod(0o700)
        self.debug = self.root / "manager" / "debug.log"
        self.debug.write_text("")
        self.debug.chmod(0o600)
        self.worker = Path(self.tmp.name) / "worker"
        self.worker.write_text(WORKER)
        self.worker.chmod(0o700)
        self.screen = Path(self.tmp.name) / "screen.log"
        self.hold = FakeHold(self.tmp.name)
        self.env = dict(os.environ, NBT_FAKE_SCREEN_LOG=str(self.screen),
                        **self.hold.env, **fake_layer_manager(self.tmp.name))
        self.state_path = Path(self.env["NBT_FAKE_LM_STATE"])
        self.calls = Path(self.env["NBT_FAKE_LM_LOG"])
        self.process = None

    def tearDown(self):
        self.hold.stop()
        if self.process and self.process.poll() is None:
            self.process.kill()
            self.process.wait(timeout=10)
        self.tmp.cleanup()

    def state(self):
        return json.loads(self.state_path.read_text())

    def put_state(self, state):  # atomic, as the fake LayerManager reads it any time
        temporary = self.state_path.with_suffix(".tmp")
        temporary.write_text(json.dumps(state))
        os.replace(temporary, self.state_path)

    def start(self, worker=None, env=None):
        self.process = subprocess.Popen([GUI, "--test-root", self.root, "--test-worker", worker or self.worker],
                                        env=env or self.env)

    def wait_for(self, predicate, timeout=8):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if predicate():
                return
            time.sleep(0.05)
        self.fail("timed out; LayerManager calls: %s" % (self.calls.read_text() if self.calls.exists() else ""))

    def shown(self):
        state = self.state()
        return state["order"] == [1290] and state["visible"] == {"256": 0, "1290": 1}

    def back(self):  # the manager on the panel again after an application
        state = self.state()
        return state["order"] == [1290] and state["visible"].get("1290") == 1

    def calls_made(self):
        return [line.split(" ", 1)[1] for line in self.calls.read_text().splitlines()]

    def test_gui_replaces_and_restores_idrive(self):
        self.start()
        # Posted and panel-sized, but off the panel until iDrive is held.
        self.wait_for(lambda: self.screen.exists() and "post\n" in self.screen.read_text())
        time.sleep(1)
        self.assertEqual(self.calls_made(), ["get screen 0"])
        screen = self.screen.read_text()
        self.assertIn("id 1290\n", screen)
        self.assertIn("size 1440x540\n", screen)
        self.assertNotIn("show\n", screen)  # LayerManager alone decides what it shows
        self.hold.send("show")
        self.wait_for(self.shown)
        calls = self.calls_made()
        # The surface is shown only once LayerManager has made it, and only in
        # place of iDrive.
        first_set = next(i for i, call in enumerate(calls) if call.startswith("set"))
        self.assertEqual(calls[first_set - 3:first_set],
                         ["get surface 1290", "get layer 0x80000000", "get screen 0"])
        self.assertEqual(calls.count("get surface 1290"), 3)
        self.assertEqual(calls[first_set], "set layer 0x80000000 render order 0x50a")
        # Source and destination are the panel, as NBT-AAD sets its surfaces.
        self.assertIn("set surface 1290 source region 0 0 1440 540", calls)
        self.assertIn("set surface 1290 destination region 0 0 1440 540", calls)
        self.process.send_signal(signal.SIGTERM)
        self.assertEqual(self.process.wait(timeout=10), 0)
        state = self.state()
        self.assertEqual(state["order"], [256])
        self.assertEqual(state["visible"], {"256": 1, "1290": 0})
        text = self.debug.read_text()
        self.assertIn("surface 1290: on the panel in place of iDrive", text)
        self.assertIn("surface 1290: iDrive restored", text)

    def test_gui_leaves_android_auto_alone(self):
        self.hold.start()
        self.start()
        self.wait_for(lambda: "on the panel in place of iDrive" in self.debug.read_text())
        # Android Auto took the layer (NBT-AAD's own surface 1282) without
        # iDrive's focus moving: the hidden manager must not keep the knob.
        state = self.state()
        state["order"] = [1282]
        self.put_state(state)
        self.assertEqual(self.process.wait(timeout=5), 0)
        self.assertEqual(self.state()["order"], [1282])
        self.assertNotIn("render order 0x100", self.calls.read_text())
        text = self.debug.read_text()
        self.assertIn("surface 1290: no longer on the panel", text)
        self.assertIn("another surface took the panel", text)
        self.assertIn("surface 1290: iDrive already had the panel", text)

    def test_screen_busy_once(self):
        self.start(env=dict(self.env, NBT_FAKE_SCREEN_BUSY="once"))
        self.wait_for(lambda: self.process.poll() is not None or
                      (self.screen.exists() and "post\n" in self.screen.read_text()))
        self.assertIn("window-busy\ndestroy-context\n", self.screen.read_text())
        self.assertIn("post\n", self.screen.read_text())
        self.assertEqual(self.calls_made(), ["get screen 0"])

    def test_screen_busy_persistent(self):
        self.start(env=dict(self.env, NBT_FAKE_SCREEN_BUSY="always"))
        self.assertEqual(self.process.wait(timeout=10), 1)
        self.assertEqual((self.root / "gui-stage").read_text(),
                         f"{self.process.pid} closing.done (start.screen.{errno.EBUSY})\n")
        self.assertEqual(self.screen.read_text().count("window-busy"), 2)
        self.assertEqual(self.screen.read_text().count("destroy-context"), 2)
        self.assertEqual(self.calls_made(), ["get screen 0"])

    def test_gui_ends_without_a_restart_when_layer_manager_is_silent(self):
        # dev79, 33 s after a boot: no answer, so no panel size; the launcher
        # restarts a GUI that fails, holding iDrive again each time.
        started = time.monotonic()
        self.start(env=dict(self.env, NBT_FAKE_LM_HANG_S="10"))
        self.assertEqual(self.process.wait(timeout=10), 0)
        self.assertLess(time.monotonic() - started, 6)
        text = self.debug.read_text()
        self.assertIn("screen window: panel size unknown", text)
        self.assertIn("exit (LayerManager did not answer), status 0", text)

    def test_gui_keeps_its_heartbeat_while_layer_manager_is_slow(self):
        # The plugin takes a GUI silent for 1.5 s as gone, the launcher after 3 s.
        self.hold.start()
        self.start(env=dict(self.env, NBT_FAKE_LM_HANG_S="2.5", NBT_FAKE_LM_HANG_ON="get surface"))
        liveness = self.hold.liveness
        self.wait_for(liveness.exists)
        oldest = 0
        deadline = time.monotonic() + 15
        while not self.shown() and time.monotonic() < deadline:
            try:
                beat = int(liveness.read_text().split()[1])
            except (OSError, IndexError, ValueError):
                beat = None
            if beat is not None:
                oldest = max(oldest, time.monotonic_ns() // 1000000 - beat)
            time.sleep(0.05)
        self.assertTrue(self.shown())
        self.assertGreaterEqual(self.calls_made().count("get surface 1290"), 3)
        self.assertLess(oldest, 1200)

    def app_env(self, script_ms, extra_lines=()):
        script = push_script(Path(self.tmp.name) / "controller", script_ms, extra_lines)
        worker = Path(self.tmp.name) / "app-worker"
        worker.write_text(APP_WORKER)
        worker.chmod(0o700)
        env = dict(self.env, NBT_TEST_INPUT_LIBRARY=str(BUILD / "libfake_dsi.so"),
                   NBT_FAKE_DSI_SCRIPT=str(script), NBT_FAKE_DSI_LOG=str(Path(self.tmp.name) / "dsi.log"))
        return worker, env

    def test_gui_hands_the_panel_to_the_application(self):
        state = self.state()
        state["bound_after"] = 1
        self.put_state(state)
        self.hold.start()
        worker, env = self.app_env(2500)
        self.start(worker, env)
        # The push starts "test"; the worker's "OK screen" hands it the panel.
        self.wait_for(lambda: "surface 1291: on the panel" in self.debug.read_text(), timeout=10)
        self.assertEqual(self.state()["order"], [1291])
        self.assertEqual(self.state()["visible"], {"256": 0, "1290": 0, "1291": 1})
        calls = self.calls_made()
        self.assertIn("set surface 1291 source region 0 0 1440 540", calls)
        # The manager stays until the application's surface is up, then the
        # two swap: the held (frozen) iDrive screen never shows in between.
        orders = [call for call in calls if "render order" in call]
        self.assertEqual(orders, ["set layer 0x80000000 render order 0x50a",
                                  "set layer 0x80000000 render order 0x50b"])
        swap = calls.index("set layer 0x80000000 render order 0x50b")
        self.assertIn("set surface 1290 visibility 0", calls[swap:])
        self.assertNotIn("set surface 256 visibility 1", calls)
        text = self.debug.read_text()
        self.assertIn("handing the panel to test", text)
        self.assertIn("surface 1291: on the panel in place of surface 1290", text)
        self.assertNotIn("iDrive restored", text)
        self.assertIsNone(self.process.poll())
        # The application ended: its window, and with it its surface, are gone.
        # The manager comes back, iDrive still held under it.
        state = self.state()
        state["order"] = []
        self.put_state(state)
        self.wait_for(self.back)
        self.assertIsNone(self.process.poll())
        text = self.debug.read_text()
        self.assertIn("surface 1291: no longer on the panel", text)
        self.assertIn("test left the panel; the manager is shown again", text)
        self.process.send_signal(signal.SIGTERM)
        self.assertEqual(self.process.wait(timeout=10), 0)
        self.assertEqual(self.state()["order"], [256])

    def test_entrynav2_never_asks_about_one_surface(self):
        # There `get surface <id>` of a window that is closing ends the unit's
        # compositor (docs/entrynav2.md): the list tells whether it is there.
        self.hold.start()
        worker, env = self.app_env(2500)
        self.start(worker, dict(env, NBT_TEST_PLATFORM="linux3.12-armv7hf", NBT_FAKE_VMOST_PUSH_MS="1500",
                                NBT_TEST_INPUT_LIBRARY=str(BUILD / "libfake_vmost.so")))
        self.wait_for(lambda: "surface 1291: on the panel" in self.debug.read_text(), timeout=10)
        time.sleep(2.5)  # watched while it is shown
        self.assertEqual(self.state()["order"], [1291])
        state = self.state()
        state.update(windows=[1290], order=[])
        self.put_state(state)
        self.wait_for(self.back)
        calls = self.calls_made()
        self.assertIn("get surfaces", calls)
        self.assertEqual([call for call in calls if call.startswith("get surface ")], [])

    def test_gui_closes_for_the_chosen_application_holding_idrive(self):
        # Android Auto (`hold`, `panel`): START answers a plain OK and its host
        # composes the layer itself once its hold begins (0.23.0 in the car: it
        # waited behind the manager until MENU closed it).
        relay = Path(self.tmp.name) / "relay"
        state = self.state()
        state["bound_after"] = 1
        self.put_state(state)
        self.hold.start()
        worker, env = self.app_env(2500)
        worker.write_text(APP_WORKER.replace('b"OK screen\\n"', 'b"OK\\n"'))
        env = dict(env, NBT_TEST_HOLD_RELAY=str(relay))

        def request(word):
            relay.write_text("%d 5 test %s\n" % (time.monotonic_ns() // 1000000, word))

        self.start(worker, env)
        self.wait_for(self.shown, timeout=10)
        # Not chosen yet: its hold waits behind the manager.
        request("hold")
        time.sleep(1)
        self.assertIsNone(self.process.poll())
        # The push chooses it: the manager closes at once, its hold already there.
        deadline = time.monotonic() + 10
        while self.process.poll() is None and time.monotonic() < deadline:
            request("hold")
            time.sleep(0.1)
        self.assertEqual(self.process.wait(timeout=5), 0)
        text = self.debug.read_text()
        self.assertIn("test holds iDrive; the manager closes for it", text)
        self.assertIn("exit (the application chosen holds iDrive)", text)
        self.assertEqual(self.state()["order"], [256])

    def test_shown_app_receives_touch_until_it_loses_the_panel(self):
        from test_manager_gui import ManagerGuiTests
        state = self.state()
        state["bound_after"] = 1
        self.put_state(state)
        self.hold.start()
        worker, env = self.app_env(2500)
        endpoint = self.root / "state/test/touch"
        endpoint.parent.mkdir(parents=True)
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sender:
            with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as probe:
                probe.bind(("127.0.0.1", 0))
                address = probe.getsockname()
            env["NBT_TEST_TOUCH_PORT"] = str(address[1])
            self.start(worker, env)
            # As in the car: the host opens the application's end once the GUI
            # has handed the panel over (0.10.0 tried once, before it was there).
            self.wait_for(lambda: "handing the panel to test" in self.debug.read_text())
            time.sleep(0.3)
            os.mkfifo(endpoint, 0o600)
            app = os.open(endpoint, os.O_RDONLY | os.O_NONBLOCK)
            self.addCleanup(os.close, app)

            def frame(seconds=5):
                """The next sample the GUI writes, None after `seconds`."""
                if not select.select([app], [], [], seconds)[0]:
                    return None
                header = os.read(app, 12)
                return header + os.read(app, 6 * header[2]) if header else None

            self.wait_for(lambda: "touch: taken for the shown application" in self.debug.read_text())
            self.assertEqual(frame()[2], 0)  # fresh focus
            for datagram in ManagerGuiTests.touch_datagrams(1300, 520, 1, 0):
                sender.sendto(datagram, address)
            tag, version, count, flags, _, w, h, finger, phase, x, y = struct.unpack(
                "<BBBBIHHBBHH", frame())
            self.assertEqual((tag, version, count, flags, w, h, finger, phase, x, y),
                             (84, 1, 1, 0, 1440, 540, 0, 1, 1300, 520))
            state = self.state()
            state["order"] = []
            self.put_state(state)
            self.wait_for(self.back)
            self.assertEqual(frame()[2], 0)  # cancel a finger still down
            for datagram in ManagerGuiTests.touch_datagrams(1300, 520, 2, 12):
                sender.sendto(datagram, address)
            self.assertIsNone(frame(0.3))

    def test_shown_app_has_its_touch_back_after_a_pause(self):
        """iDrive takes its focus for a moment (a Bluetooth track's update) and gives it back:
        pause, then show, the application on the panel throughout. Its touches were dropped
        from then on (0.55.1; before, they went to iDrive under it)."""
        from test_manager_gui import ManagerGuiTests
        self.put_state(dict(self.state(), bound_after=1))
        self.hold.start()
        worker, env = self.app_env(2500)
        endpoint = self.root / "state/test/touch"
        endpoint.parent.mkdir(parents=True)
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sender:
            with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as probe:
                probe.bind(("127.0.0.1", 0))
                address = probe.getsockname()
            env["NBT_TEST_TOUCH_PORT"] = str(address[1])
            self.start(worker, env)
            self.wait_for(lambda: "handing the panel to test" in self.debug.read_text())
            time.sleep(0.3)
            os.mkfifo(endpoint, 0o600)
            app = os.open(endpoint, os.O_RDONLY | os.O_NONBLOCK)
            self.addCleanup(os.close, app)

            def frame(seconds=5):
                if not select.select([app], [], [], seconds)[0]:
                    return None
                header = os.read(app, 12)
                return header + os.read(app, 6 * header[2]) if header else None

            def touched(x, y, finger):
                for datagram in ManagerGuiTests.touch_datagrams(x, y, finger, 0):
                    sender.sendto(datagram, address)
                got = frame()
                self.assertIsNotNone(got, "the application got no touch")
                return struct.unpack("<BBBBIHHBBHH", got)[2:3] + struct.unpack("<BBBBIHHBBHH", got)[9:]

            self.wait_for(lambda: "touch: taken for the shown application" in self.debug.read_text())
            self.assertEqual(frame()[2], 0)  # fresh focus
            self.assertEqual(touched(1300, 520, 1), (1, 1300, 520))
            self.hold.send("pause")
            self.wait_for(lambda: "iDrive signal pause; test on the panel" in self.debug.read_text())
            self.assertEqual(frame()[2], 0)  # the finger still down is cancelled
            self.assertEqual(self.state()["order"], [1291])  # it keeps the panel
            time.sleep(0.3)
            self.hold.send("show")
            self.wait_for(lambda: self.debug.read_text().count("iDrive signal show") == 2)
            self.wait_for(lambda: self.debug.read_text().count("touch: taken for the shown application") == 2)
            self.assertEqual(frame()[2], 0)  # fresh focus again
            self.assertEqual(touched(700, 260, 2), (1, 700, 260))
            self.assertIsNone(self.process.poll())

    def idrive_touch(self, env):
        """iDrive's own socket on the touch port, bound before the manager's as in the
        car. Returns `finger()`: a finger down on the panel; whether iDrive felt it."""
        from test_manager_gui import ManagerGuiTests
        idrive = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.addCleanup(idrive.close)
        # Not SO_REUSEPORT: Linux spreads the datagrams over sockets that all have it.
        idrive.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        idrive.bind(("", 0))
        port = idrive.getsockname()[1]
        env["NBT_TEST_TOUCH_PORT"] = str(port)
        screen, camera = (socket.socket(socket.AF_INET, socket.SOCK_DGRAM) for _ in range(2))
        for sender in (screen, camera):
            self.addCleanup(sender.close)
            sender.bind(("127.0.0.1", 0))
        env["NBT_TEST_TOUCH_CONTROLLER"] = "127.0.0.1 %d" % screen.getsockname()[1]

        def felt(sender, datagrams, seconds):
            for datagram in datagrams:
                sender.sendto(datagram, ("127.0.0.1", port))
            count = 0
            while select.select([idrive], [], [], seconds)[0]:
                idrive.recv(512)
                count += 1
            return count > 0

        def finger(seconds=0.1):
            return felt(screen, ManagerGuiTests.touch_datagrams(45, 30, 1, 0), seconds)

        # The camera of BMW Gesture Control, "volume up", on the same port.
        self.gesture = lambda: felt(camera, [bytes.fromhex("b53080050000000b0000000000000000030000")], 0.1)
        return finger

    def test_finger_on_an_app_without_touch_never_reaches_idrive(self):
        """NBT EVO, 0.55.0 and older: a finger on Snes9x worked iDrive's screen under it, and in the
        upper left corner took the driver out of the application."""
        self.put_state(dict(self.state(), bound_after=1, windows=[1290]))
        self.hold.start()
        worker, env = self.app_env(2500)
        finger = self.idrive_touch(env)
        self.assertTrue(finger())  # iDrive's own screen
        self.start(worker, env)
        self.wait_for(lambda: "touch: taken while the manager is shown" in self.debug.read_text())
        self.assertFalse(finger())
        # Starting: its picture is not there yet, the manager's wait is on the panel.
        self.wait_for(lambda: "handing the panel to test" in self.debug.read_text())
        time.sleep(0.3)
        self.assertFalse(finger())
        self.put_state(dict(self.state(), windows=[1290, 1291]))
        self.wait_for(lambda: "surface 1291: on the panel" in self.debug.read_text())
        time.sleep(0.3)
        self.assertFalse(finger())
        self.wait_for(self.gesture, timeout=2)  # a hand's gestures stay iDrive's
        self.assertFalse(finger())
        # It ends: the manager is back, and iDrive felt nothing between the two.
        Path(str(worker) + ".ended").touch()
        felt = []
        self.wait_for(lambda: felt.append(finger(0.02)) or self.back())
        self.assertNotIn(True, felt)
        self.assertNotIn("touch: taken for the shown application", self.debug.read_text())
        self.assertIsNone(self.process.poll())
        # iDrive takes the screen: its touches are its own again.
        self.hold.send("aside")
        self.assertEqual(self.process.wait(timeout=10), 0)
        self.assertTrue(finger())

    def test_idrive_has_its_touches_back_over_an_app_without_touch(self):
        """The camera, a call or MENU over such an application."""
        self.put_state(dict(self.state(), bound_after=1))
        self.hold.start()
        worker, env = self.app_env(2500)
        finger = self.idrive_touch(env)
        self.start(worker, env)
        self.wait_for(lambda: "surface 1291: on the panel" in self.debug.read_text())
        self.wait_for(lambda: not finger())
        self.hold.send("aside")
        self.wait_for(lambda: "iDrive signal aside; test on the panel" in self.debug.read_text())
        self.wait_for(finger, timeout=2)
        self.assertEqual(self.process.wait(timeout=10), 0)

    def fake_host(self):
        """The host of "test", running: it says "paused" when asked to pause it."""
        for private in ("state", "state/test"):
            (self.root / private).mkdir(mode=0o700)
        lock = self.root / "state/test/host.lock"
        lock.touch(mode=0o600)
        host = subprocess.Popen(
            ["/usr/bin/python3", "-c", "import fcntl, signal, sys, time\n"
             "signal.signal(signal.SIGUSR2, lambda *_: print('paused', flush=True))\n"
             "lock = open(sys.argv[1], 'r+')\nfcntl.lockf(lock, fcntl.LOCK_EX, 1)\n"
             "print('running', flush=True)\nwhile True: time.sleep(1)\n", str(lock)],
            stdout=subprocess.PIPE, text=True)
        self.addCleanup(host.stdout.close)
        self.addCleanup(host.wait)
        self.addCleanup(host.kill)
        self.assertEqual(host.stdout.readline(), "running\n")
        return host

    def app_aside(self, running):
        """iDrive takes the screen from "test", its host running or gone; the note
        the plugin brings it back from."""
        self.put_state(dict(self.state(), bound_after=1))
        self.hold.start()
        worker, env = self.app_env(2500)
        note = Path(self.tmp.name) / "app-return"
        env["NBT_TEST_APP_RETURN"] = str(note)
        host = self.fake_host()
        self.start(worker, env)
        self.wait_for(lambda: "surface 1291: on the panel" in self.debug.read_text())
        if not running:  # BACK ended it; the manager has not heard yet
            host.kill()
            host.wait()
        self.hold.send("aside")
        self.assertEqual(self.process.wait(timeout=10), 0)
        self.assertIn("iDrive signal aside; test on the panel", self.debug.read_text())
        if running:
            self.assertEqual(host.stdout.readline(), "paused\n")
        return note.read_text() if note.exists() else ""

    def test_app_left_for_idrive_is_noted_to_come_back(self):
        self.assertRegex(self.app_aside(running=True), r"^\d+ start test\n$")
        self.assertIn("test paused while iDrive is shown", self.debug.read_text())

    def test_app_that_has_ended_is_not_noted_to_come_back(self):
        """BACK, then MENU within the second the manager takes to hear that the
        application ended: the next camera or call brought it back, started anew."""
        self.assertEqual(self.app_aside(running=False), "")
        self.assertNotIn("test paused", self.debug.read_text())

    def kept_app(self, refuse=False):
        """iDrive's Driving Experience Control display (1695) over "test": the plugin's
        aside marked kept (include/nbt/gui/brief_aside.hpp). The GUI and the worker stay,
        the application paused; the worker notes each request, and refuses the next
        START of "test" when `refuse`."""
        self.put_state(dict(self.state(), bound_after=1))
        self.hold.start()
        worker, env = self.app_env(2500)
        env["NBT_TEST_APP_RETURN"] = str(Path(self.tmp.name) / "app-return")
        text = worker.read_text()
        split = "        line, pending = pending.split(b\"\\n\", 1)\n"
        start = "        if line == b\"START test\":\n"
        self.assertEqual((text.count(split), text.count(start)), (1, 1))
        text = text.replace(split, split + "        open(sys.argv[0] + \".lines\", \"a\").write(line.decode() + \"\\n\")\n")
        text = text.replace(start, "        if line == b\"START test\" and os.path.exists(sys.argv[0] + \".refuse\"):\n"
                                   "            reply = b\"ERR quarantined\\n\"\n" + start.replace("if", "elif", 1))
        worker.write_text(text)
        host = self.fake_host()
        self.start(worker, env)
        self.wait_for(lambda: "surface 1291: on the panel" in self.debug.read_text(), timeout=10)
        if refuse:
            Path(str(worker) + ".refuse").touch()
        self.hold.send("aside", "keep")
        self.wait_for(lambda: "kept for iDrive's short display" in self.debug.read_text())
        self.assertEqual(host.stdout.readline(), "paused\n")
        time.sleep(0.5)
        self.assertIsNone(self.process.poll())  # the same GUI and worker, the list hidden
        self.assertNotIn(1290, self.state()["order"])
        self.assertNotIn(1291, self.state()["order"])
        starts = lambda: (Path(str(worker) + ".lines").read_text().splitlines()).count("START test")
        self.assertEqual(starts(), 1)
        return host, starts

    def test_kept_app_resumes_when_idrive_gives_the_screen_back(self):
        host, starts = self.kept_app()
        self.hold.send("show", "resume")
        self.wait_for(lambda: "test resumed after" in self.debug.read_text())
        self.wait_for(lambda: starts() == 2)  # the worker's show, no fresh start of the manager
        self.wait_for(lambda: self.debug.read_text().count("surface 1291: on the panel") == 2)
        self.assertEqual(self.state()["order"], [1291])
        self.assertNotIn("not resumed", self.debug.read_text())
        self.assertIsNone(self.process.poll())
        self.process.send_signal(signal.SIGTERM)
        self.assertEqual(self.process.wait(timeout=10), 0)

    def test_an_app_that_ended_while_kept_is_not_started_again(self):
        """Review of PR 24: the kept application ended (BACK, a crash) while iDrive showed
        its display; the resume started it anew instead of showing the list."""
        host, starts = self.kept_app()
        host.kill()
        host.wait()
        self.hold.send("show", "resume")
        self.wait_for(lambda: "test ended while aside: the list" in self.debug.read_text())
        self.wait_for(self.back)
        time.sleep(1)
        self.assertEqual(starts(), 1)
        self.assertNotIn("test resumed after", self.debug.read_text())
        self.assertIsNone(self.process.poll())
        self.process.send_signal(signal.SIGTERM)
        self.assertEqual(self.process.wait(timeout=10), 0)

    def test_a_refused_resume_shows_the_list(self):
        """Review of PR 24: the worker refused the resume's start (ERR quarantined); the
        reason went to the list, but the list stayed hidden and the screen empty."""
        host, starts = self.kept_app(refuse=True)
        self.hold.send("show", "resume")
        self.wait_for(lambda: starts() == 2)
        self.wait_for(self.back)
        self.assertIn("test not resumed: the list", self.debug.read_text())
        self.assertIsNone(self.process.poll())
        self.process.send_signal(signal.SIGTERM)
        self.assertEqual(self.process.wait(timeout=10), 0)

    def test_a_keep_with_no_word_from_idrive_closes_after_20_s(self):
        """The plugin's resume or aside lost: the GUI's own bound (kBriefGuiMs) closes it as before."""
        self.kept_app()
        self.assertEqual(self.process.wait(timeout=30), 0)
        text = self.debug.read_text()
        self.assertIn("test kept 20 s with no word from iDrive; closing", text)
        self.assertNotIn("test resumed after", text)

    def test_app_is_paused_when_menu_comes_as_it_gets_the_panel(self):
        """EntryNav2 in the simulator, 0.55.3 and older: MENU reached the manager in the
        very step that handed the panel to the application. The manager closed and the
        application ran on, unseen."""
        self.put_state(dict(self.state(), bound_after=1, windows=[1290]))
        self.hold.start()
        worker, env = self.app_env(1500)
        script = Path(self.tmp.name) / "controller"
        push = script.read_text()
        script.unlink()
        os.mkfifo(script)
        # MENU comes from the worker, just after its answer to START: read with the panel's hand-over.
        menu = struct.pack("<IIIHHBBHB3xII", 0, 2, 0, 0x100, 0x5000, 0xE5, 3, 0xC47, 0xC, 0, 7) + bytes([1] + [0] * 6)
        reply = "        os.write(fd, reply)\n"
        text = worker.read_text()
        self.assertEqual((text.count("pending = b\"\"\n"), text.count(reply)), (1, 1))
        text = text.replace("pending = b\"\"\n", f"pending = b\"\"\nkeys = os.open({str(script)!r}, os.O_RDWR)\n"
                                                f"os.write(keys, {push.encode()!r})\n")
        worker.write_text(text.replace(reply, reply + "        if line == b\"START test\":\n"
                                                      "            __import__(\"time\").sleep(0.001)\n"
                                                      f"            os.write(keys, {(menu.hex() + chr(10)).encode()!r})\n"
                                                      "            os.close(keys)\n"))
        host = self.fake_host()
        self.start(worker, env)
        self.assertEqual(self.process.wait(timeout=10), 0)
        self.assertIn("exit (closed by the user)", self.debug.read_text())
        self.assertIn("test paused: the manager closed as it started", self.debug.read_text())
        self.assertNotIn("handing the panel to test", self.debug.read_text())
        self.assertEqual(host.stdout.readline(), "paused\n")

    def test_closing_the_manager_does_not_start_an_app_that_had_ended(self):
        """The phone opened the manager over an application that was just gone: closed,
        the manager gave the panel "back" to it, which started it anew."""
        self.put_state(dict(self.state(), bound_after=1))
        self.hold.start()
        back = struct.pack("<IIIHHBBHB3xII", 0, 2, 0, 0x100, 0x5000, 0xE5, 3, 0xC47, 0xC, 0, 7)
        worker, env = self.app_env(2500, ["WAIT 2500", (back + bytes([0, 1, 0, 0, 0, 0, 0])).hex(),
                                          "WAIT 100", (back + bytes(7)).hex()])
        self.start(worker, env)
        self.wait_for(lambda: "surface 1291: on the panel" in self.debug.read_text())
        self.hold.send("front")
        self.wait_for(self.back)
        self.assertIn("iDrive signal front (the phone); in front of test", self.debug.read_text())
        self.assertEqual(self.process.wait(timeout=10), 0)
        self.assertNotIn("the panel goes back to it", self.debug.read_text())

    def test_gui_comes_back_when_the_application_ends_leaving_its_surface(self):
        # The swap back goes straight from the application to the manager too.
        # dev35 in the car: BACK ended the test app, its surface stayed on the
        # layer and the panel stayed black until MENU.
        state = self.state()
        state["bound_after"] = 1
        self.put_state(state)
        self.hold.start()
        worker, env = self.app_env(2500)
        self.start(worker, env)
        self.wait_for(lambda: "surface 1291: on the panel" in self.debug.read_text(), timeout=10)
        time.sleep(1.5)  # RUNNING has seen it running
        Path(str(worker) + ".ended").touch()
        self.wait_for(self.back, timeout=5)
        self.assertIsNone(self.process.poll())
        # The GUI logs the swap once show() has returned, just after the order changed.
        self.wait_for(lambda: "surface 1290: on the panel in place of surface 1291" in self.debug.read_text())
        text = self.debug.read_text()
        self.assertIn("test ended; the manager is shown again", text)
        self.assertNotIn("iDrive restored", text)
        self.assertNotIn("set surface 256 visibility 1", self.calls_made())
        self.process.send_signal(signal.SIGTERM)
        self.assertEqual(self.process.wait(timeout=10), 0)
        self.assertEqual(self.state()["order"], [256])

    def test_gui_comes_back_when_the_application_window_is_gone(self):
        # dev71 in the car: Doom crashed in its first frame. Its window closed,
        # its id stayed in the render order, nothing told the GUI it ended,
        # and the panel stayed black.
        state = self.state()
        state["bound_after"] = 1
        self.put_state(state)
        self.hold.start()
        worker, env = self.app_env(2500)
        self.start(worker, env)
        self.wait_for(lambda: "surface 1291: on the panel" in self.debug.read_text(), timeout=10)
        state = self.state()
        state["windows"] = [1290]
        self.put_state(state)
        self.wait_for(self.back, timeout=6)
        self.assertIsNone(self.process.poll())
        text = self.debug.read_text()
        self.assertIn("surface 1291: its window is gone", text)
        self.assertIn("test left the panel; the manager is shown again", text)
        self.process.send_signal(signal.SIGTERM)
        self.assertEqual(self.process.wait(timeout=10), 0)
        self.assertEqual(self.state()["order"], [256])

    def test_gui_comes_back_when_the_application_never_appears(self):
        self.state_path.write_text(json.dumps({"order": [256], "visible": {"256": 1}, "bound_after": 1,
                                               "windows": [1290]}))
        self.hold.start()
        worker, env = self.app_env(2500)
        self.start(worker, env)
        self.wait_for(lambda: "handing the panel to test" in self.debug.read_text(), timeout=10)
        self.wait_for(lambda: "test did not appear" in self.debug.read_text(), timeout=15)
        self.wait_for(self.shown)
        self.wait_for(lambda: Path(str(worker) + ".fault").exists(), timeout=5)
        self.assertIsNone(self.process.poll())
        self.assertIn("surface 1291: LayerManager made none within 10 s", self.debug.read_text())
        self.process.send_signal(signal.SIGTERM)
        self.assertEqual(self.process.wait(timeout=10), 0)
        self.assertEqual(self.state()["order"], [256])

    def test_gui_forced_escape_on_held_back_stops_hung_app(self):
        state = self.state()
        state["bound_after"] = 1
        self.put_state(state)
        self.hold.start()
        key_header = struct.pack("<IIIHHBBHB3xII", 0, 2, 0, 0x100, 0x5000, 0xE5, 3, 0xC47, 0xC, 0, 7)
        hold_back = ["WAIT 1000", (key_header + bytes([0, 1, 0, 0, 0, 0, 0])).hex(), "WAIT 2800",
                     "WAIT 2800", (key_header + bytes(7)).hex()]
        worker, env = self.app_env(2000, hold_back)
        self.start(worker, env)
        self.wait_for(lambda: "surface 1291: on the panel" in self.debug.read_text(), timeout=10)
        self.wait_for(lambda: "forced escape from test; stopping" in self.debug.read_text(), timeout=12)
        self.wait_for(lambda: Path(str(worker) + ".fault").exists(), timeout=5)
        self.assertEqual(self.process.wait(timeout=10), 0)
        text = self.debug.read_text()
        self.assertIn("iDrive restored", text)
        self.assertEqual(self.state()["order"], [256])

    def test_gui_tilt_left_does_not_escape_after_5s(self):
        state = self.state()
        state["bound_after"] = 1
        self.put_state(state)
        self.hold.start()
        rot_header = struct.pack("<IIIHHBBHB3xII", 0, 2, 0, 0x100, 0x5000, 0xE5, 3, 0xC46, 0xC, 0, 5)
        tilt_left = ["WAIT 800", (rot_header + bytes([0, 0, 0, 0, 10])).hex(), "WAIT 2800",
                     "WAIT 2800", (rot_header + bytes(5)).hex()]
        worker, env = self.app_env(2000, tilt_left)
        self.start(worker, env)
        self.wait_for(lambda: "surface 1291: on the panel" in self.debug.read_text(), timeout=10)
        time.sleep(6.2)
        self.assertIsNone(self.process.poll())
        self.assertNotIn("forced escape", self.debug.read_text())
        self.assertFalse(Path(str(worker) + ".fault").exists())
        self.process.send_signal(signal.SIGTERM)
        self.assertEqual(self.process.wait(timeout=10), 0)

    def test_gui_preview_keeps_capture_off(self):
        ctrl_path = Path(self.tmp.name) / "root" / "capture-ctrl"
        self.hold.start()
        # No input library -> preview mode: capture stays off even when panel is confirmed.
        self.start()
        self.wait_for(lambda: self.state()["order"] == [1290], timeout=10)
        self.assertTrue(ctrl_path.exists())
        self.assertIn(" st=0 ", ctrl_path.read_text())
        self.process.send_signal(signal.SIGTERM)
        self.assertEqual(self.process.wait(timeout=10), 0)

    def test_gui_capture_control_requires_confirmed_panel_and_preserves_generation(self):
        ctrl_path = Path(self.tmp.name) / "root" / "capture-ctrl"
        state = self.state()
        state["bound_after"] = 1
        self.put_state(state)
        self.hold.start()
        worker, env = self.app_env(1500, ["WAIT 6000"])
        self.start(worker, env)
        self.wait_for(lambda: self.state()["order"] == [1290], timeout=10)
        self.wait_for(lambda: ctrl_path.exists() and " st=1 " in ctrl_path.read_text(), timeout=5)
        gen_mgr = [p for p in ctrl_path.read_text().split() if p.startswith("gen=")][0]
        self.wait_for(lambda: self.state()["order"] == [1291], timeout=10)
        self.wait_for(lambda: ctrl_path.exists() and " st=1 " in ctrl_path.read_text(), timeout=5)
        gen_app = [p for p in ctrl_path.read_text().split() if p.startswith("gen=")][0]
        self.assertEqual(gen_mgr, gen_app)
        self.process.send_signal(signal.SIGTERM)
        self.assertEqual(self.process.wait(timeout=10), 0)

    def test_gui_never_replaces_android_auto(self):
        # Android Auto has the panel when the manager is opened (a favourite key):
        # the manager closes rather than take keys while nobody sees it.
        self.state_path.write_text(json.dumps({"order": [1282], "visible": {"256": 0, "1282": 1},
                                               "bound_after": 1}))
        self.hold.start()
        self.start()
        self.assertEqual(self.process.wait(timeout=8), 0)
        text = self.debug.read_text()
        self.assertIn("another surface has the HMI layer", text)
        self.assertIn("the manager could not take the panel", text)
        self.assertEqual([call for call in self.calls_made() if call.startswith("set")], [])
        self.assertEqual(self.state()["order"], [1282])

    def test_no_surface_leaves_idrive_untouched(self):
        self.put_state({"order": [256], "visible": {"256": 1}, "bound_after": 10 ** 6})
        self.hold.start()
        self.start()
        self.wait_for(lambda: self.calls.exists() and self.calls.read_text().count("get surface") >= 4)
        self.assertIsNone(self.process.poll())
        self.process.send_signal(signal.SIGTERM)
        self.assertEqual(self.process.wait(timeout=10), 0)
        self.assertNotIn(" set ", self.calls.read_text())
        self.assertEqual(self.state()["order"], [256])

    def test_volume_osd_overlays_manager_and_app_and_auto_clears(self):
        state = self.state()
        state["bound_after"] = 1
        state["windows"] = [1290, 1291, 1292]
        self.put_state(state)
        self.hold.start()
        vol_header = struct.pack("<IIIHHBBHB3xII", 0, 2, 0, 0x100, 0x5000, 0x20, 0, 0xC08, 0xC, 0, 5)
        vol_lines = [
            "WAIT 3000",
            (vol_header + bytes([0x01, 0x00, 40, 0x00, 100])).hex(),
            "WAIT 200",
            (vol_header + bytes([0x01, 0x00, 45, 0x00, 100])).hex(),
        ]
        worker, env = self.app_env(1500, vol_lines)
        vol_log = Path(self.tmp.name) / "volume.log"
        env["NBT_FAKE_VOLUME_SCREEN_LOG"] = str(vol_log)
        self.start(worker, env)
        self.wait_for(lambda: self.state()["order"] == [1292, 1290], timeout=10)
        self.wait_for(lambda: self.state()["order"] == [1292, 1291], timeout=10)
        self.assertEqual(self.state()["visible"].get("1292"), 1)
        self.wait_for(lambda: vol_log.exists() and "1292 drawn\n" in vol_log.read_text(), timeout=10)
        self.wait_for(lambda: vol_log.read_text().splitlines()[-1] == "1292 clear", timeout=5)
        entries = vol_log.read_text().splitlines()
        self.assertEqual(entries[0], "1292 clear")
        self.assertGreaterEqual(entries.count("1292 drawn"), 2)
        self.process.send_signal(signal.SIGTERM)
        self.assertEqual(self.process.wait(timeout=10), 0)
        end_state = self.state()
        self.assertEqual(end_state["order"], [256])
        self.assertEqual(end_state["visible"].get("256"), 1)
        self.assertEqual(end_state["visible"].get("1292"), 0)

    def test_volume_osd_skips_announcements_and_shows_the_driver_s_changes(self):
        # crash-intake #38: iDrive sends the visible volume around a navigation
        # announcement too; the bar shows only what the driver changes.
        state = self.state()
        state["bound_after"] = 1
        state["windows"] = [1290, 1291, 1292]
        self.put_state(state)
        self.hold.start()

        def message(fblock, inst, fkt, payload):
            header = struct.pack("<IIIHHBBHB3xII", 0, 2, 0, 0x100, 0x5000, fblock, inst, fkt,
                                 0xC, 0, len(payload))
            return (header + bytes(payload)).hex()

        level = lambda value, floor: message(0x20, 0, 0xC08, [0x01, 0x00, value, floor, 100])
        table = lambda rows: message(0x03, 0, 0xC03, [0, 0] + rows)
        vol_lines = [
            "WAIT 3000",
            level(40, 0),                         # the prompt's level (a source with floor 0)
            "WAIT 70",
            table([0x01, 0xC1, 0, 0x01, 0xD0, 0]),  # its connection, 70 ms after
            "WAIT 1500",
            level(30, 25),                        # another floor: another source's volume
            "WAIT 1500",
            level(40, 0),                         # back to the music's
            "WAIT 1500",
            message(0x15, 2, 0x401, [0, 0, 2, 1]),  # the steering wheel's volume up
            "WAIT 6",
            level(42, 0),
        ]
        worker, env = self.app_env(1500, vol_lines)
        vol_log = Path(self.tmp.name) / "volume.log"
        env["NBT_FAKE_VOLUME_SCREEN_LOG"] = str(vol_log)
        self.start(worker, env)
        self.wait_for(lambda: self.state()["order"] == [1292, 1291], timeout=10)
        self.wait_for(lambda: self.debug.read_text().count(" not shown (") >= 3, timeout=15)
        text = self.debug.read_text()
        self.assertIn("volume OSD: 40% not shown (the audio sources changed)", text)
        self.assertEqual(text.count("not shown (another source's volume)"), 2)
        self.assertNotIn("drawn", vol_log.read_text() if vol_log.exists() else "")
        self.wait_for(lambda: vol_log.exists() and "1292 drawn\n" in vol_log.read_text(), timeout=10)
        self.process.send_signal(signal.SIGTERM)
        self.assertEqual(self.process.wait(timeout=10), 0)

    def test_layer_manager_control_omits_ld_preload(self):
        self.hold.start()
        worker, env = self.app_env(500)
        env_log = Path(self.tmp.name) / "lm_env.log"
        env["LD_PRELOAD"] = ""
        env["NBT_FAKE_LM_ENV_LOG"] = str(env_log)
        self.start(worker, env)
        self.wait_for(lambda: self.state()["order"] == [1290], timeout=10)
        self.process.send_signal(signal.SIGTERM)
        self.assertEqual(self.process.wait(timeout=10), 0)
        lines = env_log.read_text().splitlines()
        self.assertTrue(lines)
        self.assertTrue(all(line == "LD_PRELOAD=absent" for line in lines))


class LingeringToolTests(unittest.TestCase):
    """The launcher and the GUI it starts, both real, while LayerManagerControl answers and
    then takes seconds to end. Cars, 0.53.0 to 0.57.1 (crash-intake #46): "manager GUI
    heartbeat or lease lost" in `closing.done (run.panel)` and `closing.panel`. The GUI waited
    for the tool's end without a beat and without a limit; the launcher stops a GUI silent
    for 3 s, and the plugin takes one whose line is 1.5 s old as gone."""

    @classmethod
    def setUpClass(cls):
        import test_manager_stage  # a signed release in a managed root, as the launcher needs
        cls.stage_tests = test_manager_stage.ManagerStageTests
        cls.launcher = test_manager_stage.LAUNCHER
        cls.stage_tests.setUpClass()

    @classmethod
    def tearDownClass(cls):
        cls.stage_tests.tearDownClass()

    def setUp(self):
        self.stage = self.stage_tests("baseline")
        self.stage.setUp()
        self.addCleanup(self.stage.tearDown)
        self.stage.baseline()
        self.root = self.stage.root
        self.debug = self.root / "manager/debug.log"
        self.debug.write_text("")
        self.debug.chmod(0o600)
        self.report = self.root / "state/manager/crash.0"
        self.hold = FakeHold(self.stage.tmp.name).start()
        self.addCleanup(self.hold.stop)
        lm = fake_layer_manager(self.stage.tmp.name, bound_after=1)
        self.state_path = Path(lm["NBT_FAKE_LM_STATE"])
        self.lingering = Path(lm["NBT_FAKE_LM_STATE"] + ".lingering")
        self.addCleanup(self.end_tools)
        env = dict(os.environ, NBT_TEST_MANAGER_ROOT=str(self.root), NBT_TEST_MANAGER_GUI=str(GUI),
                   NBT_TEST_MANAGER_WORKER=str(self.stage.worker(True)), **self.hold.env, **lm)
        self.process = subprocess.Popen([self.launcher, "--open"], env=env, stdout=subprocess.DEVNULL,
                                        stderr=subprocess.DEVNULL)
        self.addCleanup(self.end_launcher)
        self.wait_for(lambda: "GUI ready after" in self.debug.read_text())
        self.wait_for(lambda: "surface 1290: on the panel" in self.debug.read_text())
        time.sleep(1.5)  # shown and watched: a check of the panel each second from here

    def end_launcher(self):
        if self.process.poll() is None:
            self.process.send_signal(signal.SIGTERM)
            try:
                self.process.wait(timeout=30)
            except subprocess.TimeoutExpired:
                self.process.kill()
                self.process.wait(timeout=10)

    def tools(self):
        """The pids of the calls that lingered, ended or not."""
        return [int(pid) for pid in self.lingering.read_text().split()] if self.lingering.exists() else []

    def end_tools(self):
        for pid in self.tools():
            try:
                os.kill(pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
        # The GUI does not wait for its last call, which still writes in the folder that goes next.
        self.wait_for(lambda: not self.of_this_test(), 15)

    def of_this_test(self):
        """The pids of the processes started with this test's LayerManager."""
        mark, found = f"NBT_FAKE_LM_STATE={self.state_path}\0".encode(), []
        for environ in Path("/proc").glob("[0-9]*/environ"):
            try:
                if mark in environ.read_bytes():
                    found.append(int(environ.parent.name))
            except OSError:  # another user's, or gone
                pass
        return found

    def wait_for(self, predicate, timeout=10):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if predicate():
                return
            time.sleep(0.05)
        self.fail("timed out; the log:\n" + self.debug.read_text())

    def order(self):
        return json.loads(self.state_path.read_text())["order"]

    def linger(self, seconds, on="", once=False):
        state = json.loads(self.state_path.read_text())
        state.update(linger_s=seconds, linger_on=on)
        if once:
            token = Path(self.stage.tmp.name) / "linger-once"
            token.touch()
            state["linger_once"] = str(token)
        self.put_state(state)

    def put_state(self, state):
        temporary = self.state_path.with_suffix(".tmp")
        temporary.write_text(json.dumps(state))
        os.replace(temporary, self.state_path)

    def watch(self, seconds, until=lambda: False):
        """The GUI for `seconds` (or `until`): the oldest its liveness line got, in ms. Fails as
        soon as the launcher reports a crash."""
        oldest = 0
        deadline = time.monotonic() + seconds
        while time.monotonic() < deadline and not until():
            if self.report.exists():
                self.fail("the launcher reported a crash:\n" + self.report.read_text())
            try:
                beat = int(self.hold.liveness.read_text().split()[1])
                oldest = max(oldest, time.monotonic_ns() // 1000000 - beat)
            except (OSError, IndexError, ValueError):
                pass  # between two writes
            time.sleep(0.05)
        return oldest

    def assert_kept(self, oldest):
        """One GUI all along, alive to the plugin, on the panel."""
        text = self.debug.read_text()
        self.assertFalse(self.report.exists(), text)
        self.assertEqual((text.count("GUI started, pid"), text.count("GUI ready after")), (1, 1), text)
        self.assertLess(oldest, 1500)
        self.assertIsNone(self.process.poll())
        self.assertEqual(self.order(), [1290])
        for line in ("another surface took the panel", "no longer on the panel", "its window is gone",
                     "exit ("):
            self.assertNotIn(line, text)

    def test_gui_keeps_its_heartbeat_while_a_tool_takes_4_s_to_end(self):
        self.linger(4.0, on="get layer", once=True)
        oldest = self.watch(8)
        self.assertEqual(len(self.tools()), 1)  # it did happen
        self.assert_kept(oldest)
        # ... and closes as ever: iDrive has its panel back.
        self.hold.send("aside")
        self.assertEqual(self.process.wait(timeout=20), 0)
        self.assertEqual(self.order(), [256])
        self.assertFalse(self.report.exists())

    def test_gui_stays_and_closes_while_every_tool_takes_4_s_to_end(self):
        self.linger(4.0)
        oldest = self.watch(9)
        self.assertGreaterEqual(len(self.tools()), 3)
        self.assert_kept(oldest)
        # MENU: the GUI closes by itself, every call of its closing lingering too
        # (`closing.panel` in the cars' reports), and iDrive has its panel back.
        self.hold.send("aside")
        self.watch(40, until=lambda: self.process.poll() is not None)
        self.assertEqual(self.process.poll(), 0, self.debug.read_text())
        text = self.debug.read_text()
        self.assertFalse(self.report.exists(), text)
        self.assertIn("exit (iDrive left the manager), status 0", text)
        self.assertIn("manager closed", text)
        self.assertEqual(text.count("GUI started, pid"), 1)
        self.assertEqual(self.order(), [256])

    def test_no_answer_about_its_window_does_not_take_the_manager_off_the_panel(self):
        """Two questions in a row that LayerManager did not answer counted as "its window is
        gone": the manager closed as if another surface had taken the panel."""
        state = json.loads(self.state_path.read_text())
        self.put_state(dict(state, hang_s=10, hang_on="get surface 1290"))
        oldest = self.watch(10)
        self.assert_kept(oldest)
        self.put_state(state)
        self.hold.send("aside")
        self.assertEqual(self.process.wait(timeout=20), 0)
        self.assertEqual(self.order(), [256])
        self.assertFalse(self.report.exists())

    def test_a_tool_that_never_ends_is_ended_and_the_gui_stays(self):
        self.linger(3600, on="get layer", once=True)
        self.watch(5, until=lambda: self.tools())
        (tool,) = self.tools()
        # Left behind at first, ended once it is 10 s old, and collected: no process, no zombie.
        oldest = self.watch(20, until=lambda: not Path("/proc/%d" % tool).exists())
        self.assertFalse(Path("/proc/%d" % tool).exists())
        self.assert_kept(max(oldest, self.watch(2)))


if __name__ == "__main__":
    unittest.main()
