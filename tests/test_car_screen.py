# SPDX-License-Identifier: MPL-2.0
"""The original NBT's car screen (nbt/display/wal.hpp): the GUI's KD window on the SDK's fake
NVIDIA stack, shown and hidden through a fake WalControl that prints its window table (as
libwal 1004f does) or writes it to a fake system log (/dev/slog's records), WalServer's notices
in that log, manager/display, and the launcher's switches."""
import os
from pathlib import Path
import socket
import struct
import subprocess
import tempfile
import time
import unittest

import test_manager_gui

GUI = test_manager_gui.GUI
LAUNCHER = test_manager_gui.LAUNCHER

FAKE = Path(os.environ.get("NBT_SDK_DIR", Path(__file__).resolve().parents[2] / "sdk")) / \
    "tests/fake_kd.c"
CLEAN = "live windows=0 surfaces=0 contexts=0 displays=0 locked=0"
# iDrive at z 5, the camera's and the videos' windows hidden at 1 to 3: ours goes to 4.
TABLE = [(0x100, 5, True), (0x400, 1, False), (0x41c, 2, False), (0x41d, 3, False)]
# A unit's own table (installer #4), the menu's window left out.
M15392A = [(0x0, 0, False), (0x100, 256, True), (0x200, 512, False), (0x201, 513, False), (0x202, 511, False),
           (0x207, 0, False), (0x310, 784, False), (0x330, 0, False), (0x400, 300, False)]


# WalControl's lines as it logs them, one system log event each.
def table_text(windows):
    return "".join(f"[wal] Window id: {id}\n[wal] Z-Order:    {z}\n"
                   f"[wal] Is visible: {'true' if shown else 'false'}\n"
                   for id, z, shown in windows)


# The table as libwal 1004f prints it (its own formats; what a window's block holds besides).
def printed_text(windows):
    rule = "[wal] " + "-" * 54 + "\n"
    blocks = "".join(
        f"[wal] Window id: {id}\n[wal] Window name: W{id}\n{rule}"
        "[wal] Destination Viewport:  [0/0] [1280/480]\n"
        "[wal] Source      Viewport:  [0/0] [1280/480]\n[wal] Buffer      Size:      [1280/480]\n"
        f"[wal] Z-Order:    {z}\n[wal] Alpha:      255\n"
        f"[wal] Is visible: {'true' if shown else 'false'}\n[wal] Type:       1\n"
        "[wal] Watchdogs active  : false\n[wal] Was never rendered: false\n"
        f"[wal] fps:        0.000000\n{rule}" for id, z, shown in windows)
    return ("[wal] version = 1004f, build date = Feb 26 2014 08:29:41\n"
            f"[wal] current used WAL only heap: 8192 bytes\n[wal] {'=' * 54}\n{blocks}"
            "[wal] pid =    12345, size =   70429696 =   68779k =   67M: HMI\n"
            "[wal] TOTAL           size =  140859392 =  137558k =  134M\n")


# A slogf() as /dev/slog gives it (sys/slog.h): three header words, the text ending in a NUL.
def slog_event(text, severity=5):
    data = text.encode() + b"\0"
    words = (len(data) + 3) // 4
    return struct.pack("<III", words << 16 | 8 | severity, 0x204e24, 0) + data.ljust(words * 4,
                                                                                 b"\0")


def notice(path, change):
    """A WalServer notice, appended to the fake system log."""
    with open(path, "ab") as out:
        out.write(slog_event(f"[wal::WalServerInterface::processEventChanged:1735] {change}", 4))


FAKE_WAL_CONTROL = f"""#!/usr/bin/env python3
import os, struct, sys

def slog_event(text, severity=5):
    data = text.encode() + b"\\0"
    words = (len(data) + 3) // 4
    return struct.pack("<III", words << 16 | 8 | severity, 0x204e24, 0) + data.ljust(words * 4,
                                                                                 b"\\0")
with open(os.environ["NBT_FAKE_WAL_LOG"], "a") as log:
    log.write(" ".join(sys.argv[1:]) + "\\n")
if sys.argv[1:] == ["info"]:
    lines = [f"[wal::libwal] version = 1004f, build date = Feb 26 2014 10:00:00, "
             f"pid = {{os.getpid()}}"]
    with open(os.environ["NBT_FAKE_WAL_TABLE"]) as table:
        text = table.read()
    if os.environ.get("NBT_FAKE_WAL_PRINTS"):  # its log then has the start line alone
        sys.stdout.write(text)
    else:
        lines += text.splitlines()
    # Another WalControl's start after so many of this one's lines, once for each number there.
    others = os.environ["NBT_FAKE_WAL_TABLE"] + ".others"
    if os.path.exists(others):
        with open(others) as names:
            left = names.read().split()
        if left:
            lines.insert(int(left[0]), "[wal::libwal] version = 1004f, build date = x, pid = 1")
        with open(others, "w") as names:
            names.write(" ".join(left[1:]))
    if not os.path.isdir(os.environ["NBT_TEST_WAL_EVENTS"]):  # a log that cannot be read
        with open(os.environ["NBT_TEST_WAL_EVENTS"], "ab") as out:
            out.write(b"".join(slog_event(line) for line in lines))
"""


def fake_wal(work, windows, prints=False):
    """A fake WalControl whose `info` prints (or logs) the table file's text; the env to use it."""
    work = Path(work)
    tool, table, slog = work / "WalControl", work / "wal-table", work / "slog"
    tool.write_text(FAKE_WAL_CONTROL)
    tool.chmod(0o755)
    table.write_text((printed_text if prints else table_text)(windows))
    # An older dump first: only WalControl's own counts.
    slog.write_bytes(slog_event("[wal::libwal] version = 1004f, build date = x, pid = 1") +
                     b"".join(slog_event(line) for line in
                              table_text([(0x100, 9, True)]).splitlines()))
    return dict(NBT_TEST_WAL_CONTROL=str(tool), NBT_TEST_WAL_EVENTS=str(slog),
                NBT_FAKE_WAL_LOG=str(work / "wal.log"), NBT_FAKE_WAL_TABLE=str(table),
                NBT_FAKE_WAL_PRINTS="1" if prints else "")


class CarScreenTests(unittest.TestCase):
    prints = False  # the fake WalControl's table: in its log

    def text(self, windows):
        return (printed_text if self.prints else table_text)(windows)

    @classmethod
    def setUpClass(cls):
        cls.libs_dir = tempfile.TemporaryDirectory()
        cls.libs = Path(cls.libs_dir.name)
        built = subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(cls.libs / "libKD.so"),
                                str(FAKE)], capture_output=True, text=True, check=False)
        if built.returncode:
            raise RuntimeError(built.stderr)
        for name in ("libEGL.so", "libGLESv2_CM.so"):
            (cls.libs / name).symlink_to("libKD.so")

    @classmethod
    def tearDownClass(cls):
        cls.libs_dir.cleanup()

    def setUp(self):
        try:
            left, right = socket.socketpair()
        except PermissionError:
            self.skipTest("sandbox blocks local socket traffic")
        left.close()
        right.close()
        test_manager_gui.ManagerGuiTests.setUp(self)
        work = Path(self.tmp.name)
        (self.root / "state" / "manager").mkdir(parents=True, mode=0o700)  # as installed
        (self.root / "state").chmod(0o700)
        (work / "WAL").touch()
        self.kd = work / "kd.log"
        wal = fake_wal(work, TABLE, self.prints)
        self.wal = Path(wal["NBT_FAKE_WAL_LOG"])
        self.slog = Path(wal["NBT_TEST_WAL_EVENTS"])
        self.table = Path(wal["NBT_FAKE_WAL_TABLE"])
        self.debug = self.root / "manager" / "debug.log"
        self.debug.write_text("")
        self.debug.chmod(0o600)
        self.env.update(wal, NBT_TEST_PLATFORM="qnx6.5-x86", NBT_TEST_DISPLAY_LIBS=str(self.libs),
                        NBT_TEST_WAL_DEVICE=str(work / "WAL"), NBT_FAKE_KD_LOG=str(self.kd),
                        NBT_TEST_MANAGER_ROOT=str(self.root))

    def tearDown(self):
        test_manager_gui.ManagerGuiTests.tearDown(self)

    def wait_for(self, predicate, seconds=8):
        deadline = time.monotonic() + seconds
        while time.monotonic() < deadline:
            if predicate():
                return
            time.sleep(0.02)
        self.fail("timed out; log:\n" + self.debug.read_text()[-3000:])

    def start(self, **env):
        process = subprocess.Popen([GUI, "--test-root", self.root, "--test-worker", self.worker],
                                   env=dict(self.env, **env))
        self.processes.append(process)
        return process

    def lines(self, path):
        return path.read_text().splitlines() if path.exists() else []

    def gate(self):
        path = self.root / "manager" / "display"
        return path.read_text() if path.exists() else None

    def launcher(self, verb):
        run = subprocess.run([LAUNCHER, verb], env=self.env, capture_output=True, text=True,
                             timeout=10, check=False)
        return run.returncode, run.stdout.strip()

    def test_the_menu_is_shown_behind_the_videos_and_hidden_on_exit(self):
        process = self.start()
        self.wait_for(lambda: "4752 visible 1" in self.lines(self.wal))
        calls = self.lines(self.kd)
        self.assertEqual(calls[0], "kdInitializeNV")
        self.assertIn("kdSetWindowPropertycv 69 4752", calls)
        self.assertTrue([c for c in calls if c.startswith("unlock pixel")], calls)
        self.assertEqual(self.lines(self.wal)[:3], ["info", "zorder 4752 4", "4752 visible 1"])
        # The fake WalControl's log is a moment ahead of the manager's.
        shown = "WAL: 0x1290 shown at z 4 (iDrive's 5, videos' at most 3)"
        self.wait_for(lambda: shown in self.debug.read_text())
        text = self.debug.read_text()
        self.assertIn("car screen: WAL id 0x1290 (config 1, 16-bit, 1280x480), the frame 1280x480",
                      text)
        self.assertIsNone(self.gate(), "a frame shown: nothing recorded")
        time.sleep(2.5)  # no change noticed: no table dumped again
        self.assertEqual(self.lines(self.wal).count("info"), 1)
        process.terminate()
        self.assertEqual(process.wait(timeout=10), 0)
        wal = self.lines(self.wal)
        hidden = len(wal) - 1 - wal[::-1].index("4752 visible 0")
        self.assertLess(wal.index("4752 visible 1"), hidden)
        self.assertIn("zorder 4752 4752", wal[hidden:])
        self.assertEqual(self.lines(self.kd)[-1], CLEAN)

    def test_camera_changes_while_open_hide_then_recheck_before_return(self):
        process = self.start()
        self.wait_for(lambda: "4752 visible 1" in self.lines(self.wal))

        def notice_(change):
            notice(self.slog, change)

        notice_("visibility changed 768=BROWSER: 0 => 1")
        time.sleep(1.3)
        self.assertEqual(self.lines(self.wal).count("info"), 1)
        self.table.write_text(self.text([(0x100, 5, True), (0x41d, 4, True)]))
        notice_("visibility changed 1053=VIDEO: 0 => 1")
        self.wait_for(lambda: "4752 visible 0" in self.lines(self.wal))
        self.wait_for(lambda: self.lines(self.wal).count("info") >= 2)
        self.assertLess(self.lines(self.wal).index("4752 visible 0"), self.lines(self.wal).index("info", 1))
        self.table.write_text(self.text([(0x100, 5, True), (0x41d, 4, False)]))
        notice_("visibility changed 1053=VIDEO: 1 => 0")
        self.wait_for(lambda: self.lines(self.wal).count("info") >= 3)
        self.assertEqual(self.lines(self.wal).count("4752 visible 1"), 1)
        self.table.write_text(self.text([(0x100, 9, True), (0x41d, 4, False)]))
        notice_("zorder changed 256: 5 => 9")
        self.wait_for(lambda: self.lines(self.wal).count("4752 visible 1") == 2)
        self.assertEqual(self.lines(self.wal)[-2:], ["zorder 4752 8", "4752 visible 1"])
        process.terminate()
        self.assertEqual(process.wait(timeout=10), 0)

    def test_idrive_renumbering_moves_the_menu_without_hiding_it(self):
        process = self.start()
        self.wait_for(lambda: "4752 visible 1" in self.lines(self.wal))
        self.table.write_text(self.text([(0x100, 7, True), (0x400, 1, False), (0x41c, 2, False)]))
        notice(self.slog, "zorder changed 256: 5 => 7")
        self.wait_for(lambda: "zorder 4752 6" in self.lines(self.wal))
        self.assertNotIn("4752 visible 0", self.lines(self.wal))
        self.assertEqual(self.lines(self.wal).count("info"), 2)
        process.terminate()
        self.assertEqual(process.wait(timeout=10), 0)

    def test_destroyed_video_window_refreshes_the_open_menu(self):
        process = self.start()
        self.wait_for(lambda: "4752 visible 1" in self.lines(self.wal))
        self.table.write_text(self.text([(0x100, 5, True), (0x41c, 2, False), (0x41d, 3, False)]))
        with self.slog.open("ab") as out:
            out.write(slog_event("[wal::WalServer] Window 1024 == 0x400 destroyed.", 4))

        self.wait_for(lambda: self.lines(self.wal).count("info") == 2 or process.poll() is not None)
        self.assertIsNone(process.poll(), "the video-window notice stopped the GUI")
        self.assertNotIn("4752 visible 0", self.lines(self.wal))
        process.terminate()
        self.assertEqual(process.wait(timeout=10), 0)

    def test_a_record_cut_short_hides_first(self):
        process = self.start()
        self.wait_for(lambda: "4752 visible 1" in self.lines(self.wal))
        with open(self.slog, "ab") as out:  # a text record without its NUL: not read whole
            out.write(struct.pack("<III", 1 << 16 | 8 | 4, 0x204e24, 0) + b"abcd")
        self.wait_for(lambda: "4752 visible 0" in self.lines(self.wal))
        self.wait_for(lambda: self.lines(self.wal).count("4752 visible 1") == 2)
        process.terminate()
        self.assertEqual(process.wait(timeout=10), 0)

    def test_partial_or_malformed_camera_table_cannot_authorize_display(self):
        self.table.write_text(self.text(TABLE).replace("Is visible: false", "Is visible: unknown"))
        process = self.start()
        self.wait_for(lambda: "incomplete WalControl" in self.debug.read_text())
        self.assertNotIn("4752 visible 1", self.lines(self.wal))
        process.terminate()
        process.wait(timeout=10)

    def test_a_visible_camera_keeps_the_menu_hidden(self):
        self.table.write_text(self.text([(0x100, 5, True), (0x41c, 2, True)]))
        process = self.start()
        self.wait_for(lambda: "the camera or a video is on the screen" in self.debug.read_text())
        self.assertNotIn("4752 visible 1", self.lines(self.wal))
        process.terminate()
        process.wait(timeout=10)
        self.assertNotIn("4752 visible 1", self.lines(self.wal))

    def test_no_place_in_front_of_idrive_keeps_it_hidden(self):
        self.table.write_text(self.text([(0x100, 2, True), (0x41c, 1, False), (0x400, 3, False)]))
        process = self.start()
        self.wait_for(lambda: "no z behind the videos" in self.debug.read_text())
        self.assertNotIn("4752 visible 1", self.lines(self.wal))
        process.terminate()
        process.wait(timeout=10)

    def test_a_hidden_video_window_behind_idrive_leaves_the_menu_its_place(self):
        # NBT_M15392A (installer #4): 0x400 hidden at 300, behind iDrive's 256.
        self.table.write_text(self.text(M15392A))
        self.assertEqual(self.launcher("--screen-check"), (0, "SCREEN free"))
        process = self.start()
        self.wait_for(lambda: "4752 visible 1" in self.lines(self.wal))
        self.assertIn("zorder 4752 255", self.lines(self.wal))
        # The camera in that window: the menu makes way, and comes back after it.
        camera = [(i, z, i == 0x400 or shown) for i, z, shown in M15392A]
        self.table.write_text(self.text(camera))
        self.assertEqual(self.launcher("--screen-check"), (1, "SCREEN busy 0x400"))
        notice(self.slog, "visibility changed 1024=EARLYVIDEO: 0 => 1")
        self.wait_for(lambda: "4752 visible 0" in self.lines(self.wal))
        self.assertEqual(self.lines(self.wal).count("4752 visible 1"), 1)
        self.table.write_text(self.text(M15392A))
        notice(self.slog, "visibility changed 1024=EARLYVIDEO: 1 => 0")
        self.wait_for(lambda: self.lines(self.wal).count("4752 visible 1") == 2)
        # Moved in front of iDrive, still hidden: no place is left between them.
        self.table.write_text(self.text([(i, 255 if i == 0x400 else z, v) for i, z, v in M15392A]))
        notice(self.slog, "zorder changed 1024: 300 => 255")
        self.wait_for(lambda: self.lines(self.wal).count("4752 visible 0") == 2)
        process.terminate()
        self.assertEqual(process.wait(timeout=10), 0)

    def test_a_camera_behind_the_menu_is_uncovered_at_once(self):
        # Looked for once a second, it stayed covered for about half a second.
        self.table.write_text(self.text(M15392A))
        process = self.start()
        self.wait_for(lambda: "4752 visible 1" in self.lines(self.wal))
        took = []
        for i in range(1, 8):
            time.sleep(0.05 * (i % 4))
            self.table.write_text(self.text([(w, z, w == 0x400 or v) for w, z, v in M15392A]))
            began = time.monotonic()
            notice(self.slog, "visibility changed 1024=EARLYVIDEO: 0 => 1")
            self.wait_for(lambda: self.lines(self.wal).count("4752 visible 0") == i)
            took.append(time.monotonic() - began)
            self.table.write_text(self.text(M15392A))
            notice(self.slog, "visibility changed 1024=EARLYVIDEO: 1 => 0")
            self.wait_for(lambda: self.lines(self.wal).count("4752 visible 1") == i + 1)
        self.assertLess(sorted(took)[3], 0.4, took)
        process.terminate()
        self.assertEqual(process.wait(timeout=10), 0)

    def test_changes_that_hide_nothing_read_the_table_once_a_second_at_most(self):
        # iDrive's order changing on and on, then a log that cannot be read (a change may be missed:
        # the table each second). Each reading is a WalControl run, slow in the car.
        logs = [{}]
        if self.prints:  # else the table is in that log too, and nothing is shown
            logs.append({"NBT_TEST_WAL_EVENTS": self.tmp.name})
        for env in logs:
            self.wal.write_text("")
            process = self.start(**env)
            self.wait_for(lambda: "4752 visible 1" in self.lines(self.wal))
            before = self.lines(self.wal).count("info")
            end = time.monotonic() + 3
            while time.monotonic() < end:
                notice(self.slog, "zorder changed 256: 5 => 5")
                time.sleep(0.1)
            count = self.lines(self.wal).count("info") - before
            self.assertTrue(2 <= count <= 5, (env, count))
            self.assertNotIn("4752 visible 0", self.lines(self.wal))
            process.terminate()
            self.assertEqual(process.wait(timeout=10), 0)

    def test_lock_only_config_tries_gles_and_stays_headless_if_unavailable(self):
        process = self.start(NBT_FAKE_KD_L15184A="1")
        self.wait_for(lambda: "no window on this unit yet" in self.debug.read_text())
        self.assertIn("GLES menu needs glGetError", self.gate())
        calls = self.lines(self.kd)
        self.assertEqual(calls.count("kdCreateWindow"), 1)
        self.assertIn("eglMakeCurrent surface", calls)
        self.assertNotIn("4752 visible 1", self.lines(self.wal))
        process.terminate()
        self.assertEqual(process.wait(timeout=10), 0)
        self.assertEqual(self.lines(self.kd)[-1], CLEAN)

    def test_a_window_that_fails_twice_in_a_row_is_not_tried_again(self):
        for n, state in enumerate(("trying dev failed once: ", "failed dev "), 1):
            process = self.start(NBT_FAKE_KD_FAIL="surface")
            self.wait_for(lambda: self.debug.read_text().count("no window on this unit yet") == n)
            self.assertTrue(self.gate().startswith(state), self.gate())
            self.assertNotIn("4752 visible 1", self.lines(self.wal))
            process.terminate()
            self.assertEqual(process.wait(timeout=10), 0)
            self.assertEqual(self.lines(self.kd)[-1], CLEAN)
            self.kd.unlink()
        process = self.start()
        self.wait_for(lambda: self.debug.read_text().count("no window on this unit yet") == 3)
        self.assertFalse(self.kd.exists(), "not tried again in this version")
        self.assertIn("car screen not used: failed in this version:", self.debug.read_text())
        process.terminate()
        process.wait(timeout=10)
        self.assertEqual(self.launcher("--display-retry"), (0, "DISPLAY on"))

    def test_a_window_that_failed_once_is_opened_at_the_next_start(self):
        process = self.start(NBT_FAKE_KD_FAIL="surface")
        self.wait_for(lambda: "no window on this unit yet" in self.debug.read_text())
        self.assertEqual(self.launcher("--display-status"), (0, "DISPLAY trying dev"))
        process.terminate()
        self.assertEqual(process.wait(timeout=10), 0)
        process = self.start()
        self.wait_for(lambda: "4752 visible 1" in self.lines(self.wal))
        self.wait_for(lambda: self.gate() is None)
        process.terminate()
        self.assertEqual(process.wait(timeout=10), 0)

    def test_back_closes_a_manager_shown_with_no_window(self):
        # iDrive is held on the entry's state and nothing covers it: BACK is the way out,
        # not the two minutes of idling. Other input stays ignored.
        self.assertEqual(self.launcher("--display-disable"), (0, "DISPLAY off"))
        process, _ = test_manager_gui.ManagerGuiTests.run_with_controller(
            self, None, ([0, 0, 1, 0, 0, 0, 0], [0] * 7, [0, 1, 0, 0, 0, 0, 0]))
        self.assertEqual(process.wait(timeout=10), 0)
        text = self.debug.read_text()
        self.assertIn("no window on this unit yet", text)
        inputs = [line for line in text.splitlines() if "] input " in line]
        self.assertEqual(len(inputs), 3, inputs)
        self.assertTrue(all(line.endswith("(ignored: hidden)") for line in inputs), inputs)
        self.assertIn("input back (ignored: hidden)", text)
        self.assertLess(text.index("input back"), text.index("back with no window: closing"))
        self.assertIn("exit (closed by the user), status 0", text)

    def test_menu_closes_a_manager_shown_with_no_window(self):
        # iDrive on the entry's state takes MENU only at times (the HU_NBT emulator: once in
        # two): the manager leaves as with a window, iDrive then back on its list.
        self.assertEqual(self.launcher("--display-disable"), (0, "DISPLAY off"))
        process, _ = test_manager_gui.ManagerGuiTests.run_with_controller(
            self, None, ([0, 0, 1, 0, 0, 0, 0], [0] * 7, [1, 0, 0, 0, 0, 0, 0]))
        self.assertEqual(process.wait(timeout=10), 0)
        text = self.debug.read_text()
        self.assertIn("input menu (ignored: hidden)", text)
        self.assertLess(text.index("input menu"), text.index("menu with no window: closing"))
        self.assertNotIn("back with no window", text)
        self.assertIn("exit (closed by the user), status 0", text)

    def test_the_screen_check_answers_the_phone_at_once(self):
        # The plugin's open from the phone (launcher --screen-check): a camera or a video
        # visible, or no z for the menu, is busy; an unreadable table is unknown.
        self.assertEqual(self.launcher("--screen-check"), (0, "SCREEN free"))
        self.table.write_text(self.text([(0x100, 5, True), (0x41c, 2, True)]))
        self.assertEqual(self.launcher("--screen-check"), (1, "SCREEN busy 0x41c"))
        self.table.write_text(self.text([(0x100, 5, True), (0x400, 1, True)]))
        self.assertEqual(self.launcher("--screen-check"), (1, "SCREEN busy 0x400"))
        self.table.write_text(self.text([(0x100, 2, True), (0x41c, 1, False), (0x400, 3, False)]))
        self.assertEqual(self.launcher("--screen-check"), (1, "SCREEN busy 0x0"))
        self.table.write_text(self.text(TABLE).replace("Is visible: false", "Is visible: maybe"))
        self.assertEqual(self.launcher("--screen-check"),
                         (2, "SCREEN unknown incomplete WalControl window table"))
        self.assertEqual(self.lines(self.wal).count("info"), 5)
        self.assertEqual([line for line in self.lines(self.wal) if line != "info"], [])

    def others_ask(self, *after):
        """Another program asks WalControl at the same time, once for each of `after`."""
        Path(str(self.table) + ".others").write_text(" ".join(map(str, after)))

    def test_two_programs_asking_at_once_are_told_apart(self):
        # Before the first window, "no window" ended the application that had just come back;
        # between two windows, the rest was missing: the camera's, as if it were not shown.
        self.others_ask(1)
        self.assertEqual(self.launcher("--screen-check"), (0, "SCREEN free"))
        self.assertEqual(self.lines(self.wal), ["info"] * 2)
        self.table.write_text(self.text([(0x100, 5, True), (0x41c, 2, True)]))
        self.others_ask(1, 4)
        self.assertEqual(self.launcher("--screen-check"), (1, "SCREEN busy 0x41c"))
        self.assertEqual(self.lines(self.wal), ["info"] * 5)
        self.others_ask(*[4] * 50)  # without end: unknown, and soon
        code, said = self.launcher("--screen-check")
        self.assertEqual((code, said.split(" (")[0]), (2, "SCREEN unknown incomplete WalControl window table"))
        self.assertLessEqual(len(self.lines(self.wal)), 13)

    def test_the_menu_is_shown_while_another_program_asks(self):
        self.others_ask(1, 4, 1)
        process = self.start()
        self.wait_for(lambda: "4752 visible 1" in self.lines(self.wal))
        self.assertNotIn("not shown", self.debug.read_text())
        process.terminate()
        process.wait(timeout=10)

    def test_the_volume_bar_is_drawn_over_the_menu(self):
        # No window of ours carries transparency here: the bar is put over the menu's frames
        # as they are presented, then the menu alone again, its window never hidden.
        header = struct.pack("<IIIHHBBHB3xII", 0, 2, 0, 0x100, 0x5000, 0x20, 0, 0xC08, 0xC, 0, 5)
        script = Path(self.tmp.name) / "volume"
        script.write_text("WAIT 2500\n" + (header + bytes([1, 0, 40, 0, 100])).hex() + "\n")
        process = self.start(NBT_TEST_INPUT_LIBRARY=str(test_manager_gui.BUILD / "libfake_dsi.so"),
                             NBT_FAKE_DSI_SCRIPT=str(script),
                             NBT_FAKE_DSI_LOG=str(Path(self.tmp.name) / "dsi.log"))
        self.wait_for(lambda: "4752 visible 1" in self.lines(self.wal))
        self.assertIn("volume OSD: over the menu's frames", self.debug.read_text())

        # It comes in, stays 1.4 s after the step and fades, then the menu alone again.
        self.wait_for(lambda: "volume OSD: gone from the menu" in self.debug.read_text())
        text = self.debug.read_text()
        self.assertLess(text.index("volume OSD: 40% over the menu"),
                        text.index("volume OSD: gone from the menu"))
        self.assertNotIn("4752 visible 0", self.lines(self.wal))
        self.assertNotIn("surface 1292", self.debug.read_text())
        process.terminate()
        self.assertEqual(process.wait(timeout=10), 0)
        self.assertEqual(self.lines(self.kd)[-1], CLEAN)

    def test_a_call_that_never_returns_ends_the_gui_and_is_recorded(self):
        started = time.monotonic()
        process = self.start(NBT_FAKE_KD_HANG="swap")
        self.assertEqual(process.wait(timeout=15), 1)
        self.assertLess(time.monotonic() - started, 12)
        self.assertEqual(self.gate(), "trying dev failed once: presenting a frame did not return "
                                      "within 2000 ms\n")
        self.assertEqual(self.start(NBT_FAKE_KD_HANG="swap").wait(timeout=15), 1)
        self.assertEqual(self.gate(),
                         "failed dev presenting a frame did not return within 2000 ms\n")
        status, line = self.launcher("--display-status")
        self.assertEqual((status, line),
                         (0, "DISPLAY failed dev: presenting a frame did not return within 2000 ms"))

    def test_a_menu_shown_for_a_while_is_opened_again_after_a_call_that_hangs(self):
        """Manager #21, 0.60.6: a call that hung as an application ended, and no menu on that
        unit until the next version. A display that has shown the menu works: the next start
        opens it. One that hangs at its first frames stays recorded (the test above)."""
        hang = Path(self.tmp.name) / "hang"
        libs = Path(self.tmp.name) / "hanging-libs"
        libs.mkdir()
        source = libs / "fake.c"  # the fake, hanging from the moment the file is there
        source.write_text('#include <stdlib.h>\n#include <string.h>\n#include <unistd.h>\n'
                          'static char *late(const char *name) {\n'
                          '    if (!strcmp(name, "NBT_FAKE_KD_HANG"))\n'
                          f'        return access("{hang}", F_OK) ? NULL : "swap";\n'
                          '    return getenv(name);\n}\n'
                          f'#define getenv late\n#include "{FAKE}"\n')
        built = subprocess.run(["cc", "-D_GNU_SOURCE", "-shared", "-fPIC", "-O1", "-o", str(libs / "libKD.so"),
                                str(source)], capture_output=True, text=True, check=False)
        self.assertEqual(built.returncode, 0, built.stderr)
        for name in ("libEGL.so", "libGLESv2_CM.so"):
            (libs / name).symlink_to("libKD.so")
        process = self.start(NBT_TEST_DISPLAY_LIBS=str(libs))
        self.wait_for(lambda: "car screen: WAL id" in self.debug.read_text())
        time.sleep(11.5)  # proven from 10 s on
        self.assertIsNone(process.poll(), self.debug.read_text())
        hang.touch()
        self.assertEqual(process.wait(timeout=8), 1)
        log = self.debug.read_text()
        self.assertIn("presenting a frame did not return within 2000 ms; the GUI ends", log)
        self.assertRegex(log, r"it worked for 1\d s before; the next start opens it again")
        self.assertIsNone(self.gate())
        hang.unlink()
        process = self.start(NBT_TEST_DISPLAY_LIBS=str(libs))
        self.wait_for(lambda: self.debug.read_text().count("car screen: WAL id") == 2)
        self.assertNotIn("car screen not used", self.debug.read_text())
        process.terminate()
        self.assertEqual(process.wait(timeout=10), 0)

    def test_the_owner_turns_it_off_and_on(self):
        self.assertEqual(self.launcher("--display-status"), (0, "DISPLAY on"))
        self.assertEqual(self.launcher("--display-disable"), (0, "DISPLAY off"))
        self.assertEqual(self.gate(), "off\n")
        process = self.start()
        self.wait_for(lambda: "no window on this unit yet" in self.debug.read_text())
        self.assertFalse(self.kd.exists(), "no display call while off")
        self.assertIn("car screen not used: turned off", self.debug.read_text())
        process.terminate()
        process.wait(timeout=10)
        self.assertEqual(self.launcher("--display-retry"), (0, "DISPLAY off"))
        self.assertEqual(self.launcher("--display-enable"), (0, "DISPLAY on"))
        self.assertIsNone(self.gate())
        self.assertEqual(self.launcher("--display-bogus")[0], 2)


class PrintedCarScreenTests(CarScreenTests):
    """All of it with the table where the units' libwal 1004f puts it: WalControl's own output
    (NBTFoundry/manager#21, #31: "no window in WalControl's dump", and the menu closed)."""
    prints = True

    def test_two_programs_asking_at_once_are_told_apart(self):
        # Each reads its own tool's output: another's start in the log changes nothing.
        self.others_ask(*[1] * 50)
        self.assertEqual(self.launcher("--screen-check"), (0, "SCREEN free"))
        self.assertEqual(self.lines(self.wal), ["info"])

    def test_the_log_is_not_needed(self):
        self.slog.unlink()
        self.assertEqual(self.launcher("--screen-check"), (0, "SCREEN free"))

    def test_a_table_that_is_not_whole_is_refused(self):
        whole = self.text([(0x100, 5, True), (0x400, 1, False), (0x41c, 2, True)])
        cut = whole.index("[wal] TOTAL")
        long = "[wal] Window name: " + "x" * 300 + "\n"
        for bad in (whole[:cut], whole[:whole.index("[wal] Window id: 1052")],
                    whole.replace("Z-Order:    2", "Z-Order:    x"),
                    whole.replace("[wal] Z-Order:    1\n", ""),
                    whole.replace("Window id: 1024", "Window id: 256"),
                    self.text([]), whole[:cut] + long + whole[cut:],
                    self.text([(i, 9, False) for i in range(1, 80)]),
                    whole[:cut] + "[wal] pid = 1\n" * 3000 + whole[cut:]):
            self.table.write_text(bad)
            self.assertEqual(self.launcher("--screen-check"),
                             (2, "SCREEN unknown incomplete WalControl window table"), bad[-200:])
        self.table.write_text("another line\n" + whole + "and one after it\n")
        self.assertEqual(self.launcher("--screen-check"), (1, "SCREEN busy 0x41c"))


if __name__ == "__main__":
    unittest.main()
