# SPDX-License-Identifier: MPL-2.0
"""The NBT's car screen when something goes wrong (wide scan, 1 Jan 2027): a camera while the menu
stands still, a display call that hangs, odd window tables, a start or a close cut short."""
import os
from pathlib import Path
import re
import signal
import struct
import subprocess
import time
import unittest
from unittest import mock

from fake_hold import FakeHold
import test_car_screen
from test_car_screen import FAKE, GUI, LAUNCHER, TABLE, fake_wal, notice, table_text
import test_layer_manager
import test_manager_stage

GLES = Path(__file__).resolve().parent / "fake_gles.c"
BUILD = test_layer_manager.BUILD
SHOWN, HIDDEN = "4752 visible 1", "4752 visible 0"
# A unit's own windows in idle (manager #21, NBT_L15184A).
L15184A = [(0, 0, False), (256, 256, True), (512, 0, False), (514, 0, False), (519, 0, False),
           (784, 784, False), (816, 0, False)]


def hanging_display(folder, step, source=None, gles=None):
    """The fake display, whose `step` hangs from the moment the returned file is there."""
    hang, libs = Path(folder) / "hang", Path(folder) / "hanging-libs"
    libs.mkdir()
    (libs / "base.c").write_text((source or FAKE.read_text()).replace("#define _GNU_SOURCE", "") +
                                 (gles or GLES.read_text()))
    for name in ("ContentShader_vertex.shd", "ContentShader_fragment.shd"):
        (libs / name).write_bytes(b"shader")
    (libs / "fake.c").write_text(
        '#define _GNU_SOURCE\n#include <stdlib.h>\n#include <string.h>\n#include <unistd.h>\n'
        'static char *late(const char *name) {\n'
        '    if (!strcmp(name, "NBT_FAKE_KD_HANG"))\n'
        f'        return access("{hang}", F_OK) ? NULL : "{step}";\n'
        '    return getenv(name);\n}\n'
        f'#define getenv late\n#include "{libs / "base.c"}"\n')
    subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(libs / "libKD.so"),
                    str(libs / "fake.c")], check=True)
    for name in ("libEGL.so", "libGLESv2_CM.so"):
        (libs / name).symlink_to("libKD.so")
    return hang, libs


class CarScreenFaultTests(unittest.TestCase):
    """The menu alone on the fake display."""
    prints = False
    Screen = test_car_screen.CarScreenTests
    setUpClass = classmethod(Screen.setUpClass.__func__)
    tearDownClass = classmethod(Screen.tearDownClass.__func__)
    setUp, tearDown = Screen.setUp, Screen.tearDown
    text, wait_for, start = Screen.text, Screen.wait_for, Screen.start
    lines, gate = Screen.lines, Screen.gate
    del Screen

    def shown(self, **env):
        process = self.start(**env)
        self.wait_for(lambda: SHOWN in self.lines(self.wal))
        return process

    def test_a_hidden_window_at_a_negative_level_is_no_reason_to_stay_hidden(self):
        self.table.write_text(self.text(L15184A + [(785, -1, False)]))
        self.shown()

    def test_a_notice_while_the_menu_is_being_shown_asks_again(self):
        # Any notice as the table is read; the menu then closed by itself.
        tool = Path(self.env["NBT_TEST_WAL_CONTROL"])
        once = Path(self.tmp.name) / "woke"
        tool.write_text(tool.read_text() + f'''
if sys.argv[1:] == ["info"] and not os.path.exists("{once}"):
    open("{once}", "w").close()
    with open(os.environ["NBT_TEST_WAL_EVENTS"], "ab") as out:
        out.write(slog_event("[wal::WalServerInterface::processEventChanged:1] wake up", 4))
''')
        process = self.shown()
        self.assertTrue(once.exists())
        self.assertIsNone(process.poll())

    def test_a_hidden_video_behind_idrive_leaves_the_menu_its_place(self):
        """NBT_L15184A after a USB video, by its own table: App Manager closed at once, and after
        reverse the menu did not come back."""
        video = L15184A + [(1052, 1052, False)]
        self.table.write_text(self.text(video))
        self.shown()
        self.assertIn("zorder 4752 255", self.lines(self.wal))
        self.table.write_text(self.text(L15184A + [(1052, 2, True)]))
        notice(self.slog, "visibility changed 1052=VIDEO: 0 => 1")
        self.wait_for(lambda: HIDDEN in self.lines(self.wal))
        self.table.write_text(self.text(video))
        notice(self.slog, "visibility changed 1052=VIDEO: 1 => 0")
        self.wait_for(lambda: self.lines(self.wal).count(SHOWN) == 2)

    def test_the_parking_view_hides_the_menu(self):
        self.table.write_text(self.text(L15184A))
        self.shown()
        self.table.write_text(self.text([(i, 512 if i == 512 else z, v or i == 512)
                                         for i, z, v in L15184A]))
        notice(self.slog, "visibility changed 512=ASSIST: 0 => 1")
        self.wait_for(lambda: HIDDEN in self.lines(self.wal))

    def test_reverse_then_the_parking_view_alone_keep_the_menu_away_until_both_are_gone(self):
        """Out of reverse the parking view stays by itself, at the level it had hidden."""
        idle = L15184A + [(1024, 0, False)]
        def screen(*shown):
            return self.text([(i, z, v or i in shown) for i, z, v in idle])
        self.table.write_text(screen())
        self.shown()
        self.table.write_text(screen(512, 1024))
        notice(self.slog, "visibility changed 1024=EARLYVIDEO: 0 => 1")
        notice(self.slog, "visibility changed 512=ASSIST: 0 => 1")
        self.wait_for(lambda: HIDDEN in self.lines(self.wal))
        self.table.write_text(screen(512))
        notice(self.slog, "visibility changed 1024=EARLYVIDEO: 1 => 0")
        time.sleep(3.5)  # the table is read each second
        self.assertEqual(self.lines(self.wal).count(SHOWN), 1)
        self.table.write_text(screen())
        notice(self.slog, "visibility changed 512=ASSIST: 1 => 0")
        self.wait_for(lambda: self.lines(self.wal).count(SHOWN) == 2)
        time.sleep(1.5)
        self.assertEqual([line for line in self.lines(self.wal) if "visible" in line][-1], SHOWN)
        self.assertEqual(self.lines(self.wal).count(SHOWN), 2)

    def test_a_camera_shown_while_the_windows_are_read_is_uncovered_at_once(self):
        """The table read has no camera yet, its notice comes right after: not 15 s later."""
        self.table.write_text(self.text(TABLE))
        tool, armed = Path(self.env["NBT_TEST_WAL_CONTROL"]), Path(self.tmp.name) / "armed"
        after = Path(self.tmp.name) / "after"
        after.write_text(self.text([(i, z, v or i == 0x400) for i, z, v in TABLE]))
        tool.write_text(tool.read_text() + f'''
if sys.argv[1:] == ["info"] and os.path.exists("{armed}"):
    os.unlink("{armed}")
    open(os.environ["NBT_FAKE_WAL_LOG"], "a").write("camera\\n")
    with open(os.environ["NBT_TEST_WAL_EVENTS"], "ab") as out:
        out.write(slog_event("[wal::WalServerInterface::processEventChanged:1735] "
                             "visibility changed 1024=EARLYVIDEO: 0 => 1", 4))
    open("{self.table}", "w").write(open("{after}").read())
''')
        self.shown()
        armed.touch()
        notice(self.slog, "zorder changed 256=HMI: 5 => 5")  # has the table read
        self.wait_for(lambda: HIDDEN in self.lines(self.wal), seconds=3)
        calls = self.lines(self.wal)
        self.assertNotIn("info", calls[calls.index("camera"):calls.index(HIDDEN)])
        time.sleep(1.5)
        self.assertEqual(self.lines(self.wal).count(SHOWN), 1)

    def test_a_start_cut_short_once_is_tried_again_and_twice_is_not(self):
        hang, libs = hanging_display(self.tmp.name, "egl")
        for attempt in ("opening", "opening again"):
            hang.touch()
            process = self.start(NBT_TEST_DISPLAY_LIBS=str(libs))
            self.wait_for(lambda: "hang egl" in self.lines(self.kd))
            process.kill()  # the power gone, or the launcher's 5 s over
            process.wait()
            self.assertEqual(self.gate(), f"trying dev {attempt}\n")
            self.kd.unlink()
        hang.unlink()
        self.start(NBT_TEST_DISPLAY_LIBS=str(libs))
        self.wait_for(lambda: (self.gate() or "").startswith("failed"))
        self.assertEqual(self.gate(), "failed dev the last start ended while opening it\n")
        self.assertNotIn(SHOWN, self.lines(self.wal))

    def test_a_start_after_one_cut_short_shows_the_menu(self):
        (self.root / "manager/display").write_text("trying dev opening\n")
        (self.root / "manager/display").chmod(0o600)
        self.shown()
        self.wait_for(lambda: self.gate() is None)

    def test_a_close_that_hangs_does_not_keep_the_menu_away(self):
        source = FAKE.read_text()
        self.assertIn('  say("eglTerminate");', source)
        hang, libs = hanging_display(self.tmp.name, "term", source.replace(
            '  say("eglTerminate");', '  say("eglTerminate"); hang("term");'))
        process = self.shown(NBT_TEST_DISPLAY_LIBS=str(libs))
        hang.touch()
        process.terminate()
        process.wait(timeout=10)
        self.assertIn("hang term", self.lines(self.kd))
        self.assertIsNone(self.gate())
        hang.unlink()
        self.wal.unlink()
        self.shown(NBT_TEST_DISPLAY_LIBS=str(libs))

    def test_a_first_locked_frame_refused_is_drawn_by_gles(self):
        source = FAKE.read_text()
        refuses = 'named("NBT_FAKE_KD_FAIL", "swap")'
        self.assertIn(refuses, source)
        _, libs = hanging_display(self.tmp.name, "never", source.replace(
            refuses, f"({refuses} && refused++ < 2)").replace(
                "unsigned eglSwapBuffers", "static int refused;\nunsigned eglSwapBuffers"))
        process = self.shown(NBT_TEST_DISPLAY_LIBS=str(libs), NBT_TEST_SHADERS=str(libs),
                             NBT_FAKE_KD_FAIL="swap")
        self.assertIn("drawn by GLES instead", self.debug.read_text())
        self.drawn_by_gles(process)

    def test_a_unit_without_a_locked_surface_draws_the_menu_by_gles(self):
        _, libs = hanging_display(self.tmp.name, "never")
        process = self.shown(NBT_TEST_DISPLAY_LIBS=str(libs), NBT_TEST_SHADERS=str(libs),
                             NBT_FAKE_KD_L15184A="1")
        self.drawn_by_gles(process)

    def test_the_menu_comes_back_at_once_after_an_application_by_gles(self):
        """Manager #21, NBT_L15184A, every time: a context from before the application hangs a few
        frames after it. The menu came back by a restart only, 4 s later, and lost its worker."""
        gles = GLES.read_text()
        program, upload = "    GLES(CreateProgram);\n", "    GLES(TexSubImage2D);\n"
        self.assertEqual((gles.count(program), gles.count(upload)), (1, 1))
        # A program made with the `hang` file there belongs to a context from after the application.
        gles = gles.replace(program, program + '    newer = getenv("NBT_FAKE_KD_HANG") != NULL;\n').replace(
            upload, upload + '    static int frames;\n    frames += !newer && getenv("NBT_FAKE_KD_HANG");\n'
            '    if (frames > 2)\n        hang("stale");\n')
        hang, libs = hanging_display(self.tmp.name, "stale", gles=gles.replace(
            "unsigned glGetError", "static int newer;\nunsigned glGetError", 1))
        process = self.after_an_application(hang, libs)
        self.wait_for(lambda: self.lines(self.wal).count(SHOWN) == 2)
        self.wait_for(lambda: self.debug.read_text().count(" input ") >= 10)
        time.sleep(1)
        self.assertIsNone(process.poll())
        self.assertIn("car screen: opened again after an application", self.debug.read_text())
        self.assertNotIn("hang stale", self.lines(self.kd))
        hang.unlink()
        self.drawn_by_gles(process)

    def test_a_window_that_does_not_open_again_ends_the_menu_with_its_reason(self):
        """The menu had 4 s to open its window again, but the launcher ends a silent one after 3 s:
        ended as "no heartbeat", and nobody knew what had hung."""
        hang, libs = hanging_display(self.tmp.name, "egl")
        process = self.after_an_application(hang, libs)
        began = time.monotonic()
        self.assertEqual(process.wait(timeout=10), 1)
        self.assertLess(time.monotonic() - began, 3)
        self.assertIn("car screen: opening the display did not return within 2000 ms; the GUI ends",
                      self.debug.read_text())

    def after_an_application(self, hang, libs):
        """The menu drawn by GLES, an application over it, which has just ended; `hang` is there."""
        turns = []  # once the menu is back: a picture for each
        for position in [100] + [100 + n % 2 for n in range(1, 9)]:
            header = struct.pack("<IIIHHBBHB3xII", 0, 2, 0, 0x100, 0x5000, 0xE5, 3, 0xC46, 0xC, 0, 8)
            turns += ["WAIT 250", (header + bytes([1, 0, position, 0, 0, 0, 0, 0xFF])).hex()]
        script = test_layer_manager.push_script(Path(self.tmp.name) / "controller", 2500,
                                                ["WAIT 4000"] + turns)
        self.worker.write_text(test_layer_manager.APP_WORKER)
        process = self.shown(NBT_TEST_DISPLAY_LIBS=str(libs), NBT_TEST_SHADERS=str(libs),
                             NBT_FAKE_KD_L15184A="1", NBT_TEST_INPUT_LIBRARY=str(BUILD / "libfake_dsi.so"),
                             NBT_FAKE_DSI_SCRIPT=str(script), NBT_FAKE_DSI_LOG=str(Path(self.tmp.name) / "dsi.log"))
        self.wait_for(lambda: "handing the panel to test" in self.debug.read_text())
        self.table.write_text(self.text(TABLE + [(0x1291, 4, True)]))
        self.wait_for(lambda: "surface 1291: on the panel" in self.debug.read_text())
        time.sleep(1.5)  # the menu has seen it run
        hang.touch()
        self.table.write_text(self.text(TABLE))
        Path(str(self.worker) + ".ended").touch()
        return process

    def drawn_by_gles(self, process):
        calls = self.lines(self.kd)
        self.assertIn("glDrawArrays 4", calls)
        self.assertEqual([c for c in calls if c.startswith("ERROR")], [])
        self.assertIsNone(self.gate())
        process.terminate()
        self.assertEqual(process.wait(timeout=10), 0)
        self.assertEqual(self.lines(self.kd)[-1], test_car_screen.CLEAN)


class CarScreenLauncherTests(unittest.TestCase):
    """The menu under the launcher, which takes over from one that stands still."""
    @classmethod
    def setUpClass(cls):
        """A release of the NBT's, as test_manager_stage's for the other unit."""
        test_manager_stage.ManagerStageTests.setUpClass.__func__(cls)
        plugin = cls.path / "plugin"
        for path in (cls.path / "launcher", cls.path / "gui", cls.path / "worker", plugin / "libNbtManager.so"):
            elf = bytearray(path.read_bytes())
            elf[18] = 3  # EM_386
            path.write_bytes(elf)
        (cls.path / "release-1").unlink()
        subprocess.run(["python3", test_manager_stage.PACK, "--platform", "qnx6.5-x86", "--version", "v1",
                        "--sequence", "1", "--compat", "demo-1", "--key", cls.path / "manager.pem",
                        "--output", cls.path / "release-1", "--launcher", cls.path / "launcher",
                        "--gui", cls.path / "gui", "--worker", cls.path / "worker", "--plugin-dir", plugin],
                       check=True, capture_output=True)

    tearDownClass = classmethod(test_manager_stage.ManagerStageTests.tearDownClass.__func__)
    Stage = test_manager_stage.ManagerStageTests
    setUp = Stage.setUp
    upload, stage, baseline = Stage.upload, Stage.stage, Stage.baseline
    del Stage

    def wait_for(self, predicate, seconds=10):
        deadline = time.monotonic() + seconds
        while time.monotonic() < deadline:
            if predicate():
                return
            time.sleep(0.02)
        self.fail("timed out; log:\n" + self.debug.read_text()[-3000:])

    def tearDown(self):  # the folder goes after what writes in it
        if self.process:
            self.process.terminate()
            self.process.wait(20)
            # The GUI sees at its next beat that its launcher is gone, then closes.
            self.wait_for(lambda: not self.writers(), 20)
        self.tmp.cleanup()

    def writers(self):
        """Processes started with this test's folder."""
        folder, found = self.tmp.name.encode(), []
        for process in Path("/proc").glob("[0-9]*"):
            try:
                if int(process.name) != os.getpid() and folder in (process / "cmdline").read_bytes():
                    found.append(int(process.name))
            except OSError:  # ended meanwhile
                continue
        return found

    process = None

    def open(self, step):
        self.launch(step)
        self.wait_for(lambda: SHOWN in self.wal_lines())
        self.wait_for(lambda: "GUI ready" in self.debug.read_text())
        time.sleep(0.5)

    def launch(self, step, **faults):
        with mock.patch.dict(os.environ, NBT_TEST_PLATFORM="qnx6.5-x86"):
            self.baseline()
        work = Path(self.tmp.name)
        self.debug = self.root / "manager/debug.log"
        self.debug.write_text("")
        self.debug.chmod(0o600)
        self.hang, libs = hanging_display(work, step)
        worker = work / "worker"
        worker.write_text(test_layer_manager.WORKER)
        worker.chmod(0o700)
        (work / "WAL").touch()
        wal = fake_wal(work, TABLE)
        self.table, self.slog = Path(wal["NBT_FAKE_WAL_TABLE"]), Path(wal["NBT_TEST_WAL_EVENTS"])
        self.wal = Path(wal["NBT_FAKE_WAL_LOG"])
        self.hold = FakeHold(self.tmp.name).start()
        self.addCleanup(self.hold.stop)
        env = dict(os.environ, NBT_TEST_MANAGER_ROOT=str(self.root), NBT_TEST_MANAGER_GUI=str(GUI),
                   NBT_TEST_MANAGER_WORKER=str(worker), **wal, **self.hold.env,
                   NBT_TEST_PLATFORM="qnx6.5-x86", NBT_TEST_DISPLAY_LIBS=str(libs),
                   NBT_TEST_WAL_DEVICE=str(work / "WAL"), NBT_FAKE_KD_LOG=str(work / "kd.log"),
                   NBT_TEST_SHADERS=str(libs), **faults)
        self.kd = work / "kd.log"
        self.process = subprocess.Popen([LAUNCHER, "--open"], env=env, stdout=subprocess.DEVNULL,
                                        stderr=subprocess.DEVNULL)

    def wal_lines(self):
        return self.wal.read_text().splitlines() if self.wal.exists() else []

    def gui(self):
        try:
            return int(self.hold.liveness.read_text().split()[0])
        except (OSError, ValueError, IndexError):
            return 0

    def test_a_camera_while_the_menu_stands_still_is_not_covered(self):
        self.open("swap")
        gui = self.gui()
        os.kill(gui, signal.SIGSTOP)  # any stall: only the menu made way for a camera
        began = time.monotonic()
        self.table.write_text(table_text([(0x100, 5, True), (0x41d, 6, True)]))
        notice(self.slog, "visibility changed 1053=VIDEO: 0 => 1")
        self.wait_for(lambda: HIDDEN in self.wal_lines(), 2.8)
        self.assertLess(time.monotonic() - began, 2.8)
        self.assertIn("a camera or video as the GUI is silent", self.debug.read_text())
        os.kill(gui, signal.SIGKILL)

    def test_a_menu_stuck_in_the_display_comes_back_by_itself(self):
        # Manager #21: iDrive back on the screen, and the new menu waiting hidden.
        self.open("swap")
        first = self.gui()
        time.sleep(10.5)  # a display that worked: the next start opens it again
        self.hold.stop()  # iDrive held already: the plugin says nothing more
        self.hang.touch()
        self.wait_for(lambda: "did not return within" in self.debug.read_text())
        self.hang.unlink()
        self.wait_for(lambda: self.wal_lines().count(SHOWN) >= 2)
        self.assertNotEqual(self.gui(), first)
        self.assertNotIn("iDrive released", self.debug.read_text())
        report = (self.root / "state/manager/crash.0").read_text()
        self.assertIn("display.", report)

    def test_a_report_says_why_the_first_picture_did_not_reach_the_screen(self):
        # crash-intake #68: "closing.done (start.frame)" alone, whatever the display had answered.
        self.launch("never", NBT_FAKE_KD_FAIL="swap")
        report = self.root / "state/manager/crash.0"
        self.wait_for(report.exists)
        stage = re.search(r"^\[manager\] stage: .*$", report.read_text(), re.M).group()
        self.assertRegex(stage, r"^\[manager\] stage: closing\.done \(start\.frame\) "
                                r"GLES-swap-EGL-error-0x[0-9a-f]+$")
        # What the phone app keeps of such a line (mobile-app, src/crash/rules.json).
        self.assertRegex(stage, r"^\[manager\] stage: [A-Za-z0-9_.()-]{1,32}( [A-Za-z0-9_.()-]{1,32}){0,3}$")


if __name__ == "__main__":
    unittest.main()
