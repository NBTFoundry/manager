# SPDX-License-Identifier: MPL-2.0
"""What a slow, full or stuck unit must not do to the manager (wide scan, 1 Jan 2027): take the menu
away, lose an update's way back, or hold the launcher for ever."""
import fcntl
import json
import os
from pathlib import Path
import shutil
import signal
import subprocess
import time
import unittest

from fake_hold import FakeHold
import test_layer_manager
import test_manager_stage
from test_manager_stage import BUILD, GUI, LAUNCHER, run
from trouble import preload


class HeldUpTests(unittest.TestCase):
    Stage = test_manager_stage.ManagerStageTests
    setUpClass = classmethod(Stage.setUpClass.__func__)
    tearDownClass = classmethod(Stage.tearDownClass.__func__)
    setUp = Stage.setUp
    upload, stage, baseline, state = Stage.upload, Stage.stage, Stage.baseline, Stage.state
    worker, worker_that_hangs = Stage.worker, Stage.worker_that_hangs
    del Stage

    def run(self, result=None):
        self.launchers = []
        return super().run(result)

    def tearDown(self):  # the folder goes after what writes in it
        for process in self.launchers:
            process.terminate()
            process.wait(20)
        self.tmp.cleanup()

    def wait_for(self, predicate, seconds=10):
        deadline = time.monotonic() + seconds
        while time.monotonic() < deadline:
            if predicate():
                return
            time.sleep(0.05)
        self.fail("timed out; log:\n" + self.log()[-3500:])

    def log(self):
        return (self.root / "manager/debug.log").read_text()

    def launch(self, worker, **extra):
        debug = self.root / "manager/debug.log"
        if not debug.exists():
            debug.write_text("")
            debug.chmod(0o600)
        lm = test_layer_manager.fake_layer_manager(self.tmp.name, bound_after=1)
        self.order = lambda: json.loads(Path(lm["NBT_FAKE_LM_STATE"]).read_text())["order"]
        env = dict(os.environ, NBT_TEST_MANAGER_ROOT=str(self.root), NBT_TEST_MANAGER_GUI=str(GUI),
                   NBT_TEST_MANAGER_WORKER=str(worker), **lm, **extra)
        process = subprocess.Popen([LAUNCHER, "--open"], env=env, stdout=subprocess.DEVNULL,
                                   stderr=subprocess.DEVNULL)
        self.launchers.append(process)
        return process

    def on_trial(self):
        self.baseline()
        self.upload(2)
        self.assertEqual(self.stage("update").returncode, 0)

    def running(self):
        state = self.state()
        return state["phase"], state["slot"], int(state["sequence"])

    def test_a_display_tool_that_starts_late_does_not_end_the_menu(self):
        # crash-intake #61, NBT EVO, 0.60.6: ended by the launcher for its silence, in run.panel.
        self.baseline()
        late = Path(self.tmp.name) / "late"
        hold = FakeHold(self.tmp.name).start()
        self.addCleanup(hold.stop)
        worker = Path(self.tmp.name) / "plain-worker"
        worker.write_text(test_layer_manager.WORKER)
        worker.chmod(0o700)
        process = self.launch(worker, LD_PRELOAD=preload(self.tmp.name),
                              FAKE_SLOW_SPAWN=str(late), **hold.env)
        self.wait_for(lambda: self.order() == [1290])
        self.wait_for(lambda: "GUI ready" in self.log())
        gui = hold.liveness.read_text().split()[0]
        late.write_text("4500")
        self.wait_for(lambda: not late.exists())  # taken by a start
        time.sleep(5.5)
        self.assertIsNone(process.poll())
        self.assertEqual(hold.liveness.read_text().split()[0], gui, self.log()[-2000:])
        self.assertFalse((self.root / "state/manager/crash.0").exists())
        self.assertEqual(self.order(), [1290])

    def test_a_menu_that_starts_slowly_opens(self):
        # Its worker read from a disk that stood still: the menu had 5 s, and was started again.
        self.baseline()
        worker = self.worker(True)
        text = worker.read_text()
        self.assertIn('os.write(fd, b"HELLO', text)
        worker.write_text(text.replace('os.write(fd, b"HELLO',
                                       'import time; time.sleep(7)\nos.write(fd, b"HELLO', 1))
        process = self.launch(worker)
        self.wait_for(lambda: "GUI ready" in self.log(), 15)
        self.assertEqual(self.log().count("GUI started, pid"), 1)
        self.assertIsNone(process.poll())

    def test_an_update_whose_worker_hangs_is_not_confirmed_behind_a_slow_disk(self):
        # The menu's word to the launcher waited behind the slow files, and the update was kept.
        self.on_trial()
        process = self.launch(self.worker_that_hangs(1.0), NBT_TEST_SLOW_FILES_MS="4000")
        self.wait_for(lambda: "GUI ready" in self.log())
        end = time.monotonic() + 11  # the check is 5 s
        while time.monotonic() < end:
            self.assertEqual(self.state()["phase"], "trial", self.log()[-2000:])
            time.sleep(0.2)
        self.assertIsNone(process.poll())

    def test_an_update_whose_worker_keeps_hanging_goes_back_after_two_starts(self):
        self.on_trial()
        self.launch(self.worker_that_hangs(0.5))
        self.wait_for(lambda: self.running() == ("stable", "0", 1), 70)
        self.assertLessEqual(self.log().count("GUI started, pid"), 3, self.log()[-3000:])
        self.assertEqual(self.log().count("slot 1 verified"), 1)
        self.assertIn("LIST.timeout", (self.root / "state/manager/crash.0").read_text())

    def test_a_full_disk_does_not_keep_the_manager_away_before_a_trial(self):
        self.baseline()
        process = self.launch(self.worker(True))  # opened before: the lock files are there
        self.wait_for(lambda: "GUI ready" in self.log())
        process.send_signal(signal.SIGTERM)
        process.wait(timeout=20)
        self.upload(2)
        self.wait_for(lambda: self.stage("update").returncode == 0)  # its worker ends a moment later
        (self.root / "manager/debug.log").write_text("")
        folder = self.root / "state/manager"
        folder.chmod(0o500)  # no record can be written, as with a full disk
        try:
            process = self.launch(self.worker(True))
            self.wait_for(lambda: "GUI ready" in self.log())
            self.assertIn("the release before it runs", self.log())
            self.assertIn("slot 0 verified, release 1", self.log())
            self.assertIsNone(process.poll())
        finally:
            folder.chmod(0o700)
        process.send_signal(signal.SIGTERM)
        process.wait(timeout=20)
        # Room again: the update is tried and kept.
        self.launch(self.worker(True))
        self.wait_for(lambda: self.running() == ("stable", "1", 2), 15)

    def test_a_state_held_by_another_process_for_a_moment_is_waited_for(self):
        self.baseline()
        with open(self.root / "state/manager/lock", "a") as lock:
            fcntl.lockf(lock, fcntl.LOCK_EX)
            process = self.launch(self.worker(True))
            time.sleep(0.4)
        self.wait_for(lambda: "GUI ready" in self.log())
        self.assertIsNone(process.poll())

    def test_a_disk_that_fills_up_during_a_trial_leaves_the_menu_open(self):
        self.on_trial()
        process = self.launch(self.worker(True))
        folder = self.root / "state/manager"
        self.wait_for(lambda: "GUI ready" in self.log())
        folder.chmod(0o500)
        try:
            self.wait_for(lambda: "tried again in 15 s" in self.log(), 12)
            time.sleep(1)
            self.assertIsNone(process.poll())
        finally:
            folder.chmod(0o700)
        self.wait_for(lambda: self.running() == ("stable", "1", 2), 20)
        self.assertEqual(self.log().count("GUI started, pid"), 1)

    def test_an_update_leaves_room_for_its_own_records(self):
        self.baseline()
        self.upload(2)
        library = preload(self.tmp.name)
        probe = [test_manager_stage.STAGE, self.root, "update"]
        result = run(*probe, env=dict(os.environ, LD_PRELOAD=library, FAKE_FREE=str(700 * 1024)))
        self.assertIn(b"insufficient staging space", result.stderr)
        self.assertEqual(self.running(), ("stable", "0", 1))
        result = run(*probe, env=dict(os.environ, LD_PRELOAD=library, FAKE_FREE=str(2500 * 1024)))
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_an_update_counts_the_room_of_the_release_it_replaces(self):
        # Refused on a nearly full disk, though the slot it goes to held an older release.
        self.baseline()
        self.upload(2)
        older = self.root / "manager/slots/1/worker"
        older.write_bytes(bytes(2 << 20))
        older.chmod(0o700)
        env = dict(os.environ, LD_PRELOAD=preload(self.tmp.name), FAKE_FREE=str(700 * 1024))
        result = run(test_manager_stage.STAGE, self.root, "update", env=env)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(older.read_bytes(), (self.path / "worker-2").read_bytes())

    def test_a_child_that_cannot_be_ended_is_left_behind(self):
        app = self.root / "apps/test/bin/app"
        for part in ("apps/test/bin", "state/test"):
            (self.root / part).mkdir(parents=True, mode=0o700)
        for path in (self.root / "apps", self.root / "apps/test"):
            path.chmod(0o700)
        shutil.copyfile(BUILD / "test-app-host", app)
        app.chmod(0o700)
        env = dict(os.environ, LD_PRELOAD=preload(self.tmp.name), FAKE_UNKILLABLE="1")
        began = time.monotonic()
        result = subprocess.run([BUILD / "process-probe", self.root, "test", "stop"], env=env,
                                capture_output=True, timeout=25, check=False)
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertLess(time.monotonic() - began, 15)


if __name__ == "__main__":
    unittest.main()
