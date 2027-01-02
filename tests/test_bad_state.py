# SPDX-License-Identifier: MPL-2.0
"""Nothing kept on the car may close the manager (NBTFoundry/manager#18: a 17th application
made `LIST` fail, the GUI ended its worker on the first answer, the launcher started both
again, for good; the phone's list answered 503 and manager updates were refused, so no fixed
release could reach the car).

Each state of the corpus is a managed root the real host launcher, GUI and worker meet:
the manager opens and stays open, the list shows the applications that are in order, a paired
phone gets its list, the application at fault can be uninstalled, a manager update is staged,
and no crash report is written. The GUI owns the worker's channel while it runs, so the
worker is asked a second time over a channel of the test's own."""
import fcntl
import os
from pathlib import Path
import shutil
import signal
import socket
import subprocess
import tempfile
import time
import unittest

from fake_hold import FakeHold
from phone_client import SoftwarePhone
import scratch
from test_layer_manager import fake_layer_manager

ROOT = Path(__file__).resolve().parents[1]
BUILD = Path(os.environ.get("NBT_BUILD_DIR", ROOT / "build"))
LAUNCHER, GUI, DAEMON = BUILD / "launcher-host", BUILD / "manager-gui-host", BUILD / "managerd-test"
STAGE, STORE = BUILD / "manager-stage-probe", BUILD / "manager-store-probe"
PACK = ROOT / "tools/package_release.py"
RECORD = ("NBTSTATE1\nsequence=00000000000000000001\nhighwater=00000000000000000001\n"
          "version=v1\nsha256=" + "1" * 64 + "\n")
GOOD = ["alpha", "beta"]


def run(*args, env=None):
    return subprocess.run([str(arg) for arg in args], env=env, capture_output=True, check=False)


class BadStateFixture(unittest.TestCase):
    """A car with NBT Manager release 1, release 2 at hand, and two applications in order."""

    @classmethod
    def setUpClass(cls):
        cls.assets = tempfile.TemporaryDirectory()
        cls.path = Path(cls.assets.name)
        key = cls.path / "manager.pem"
        for args in (("genpkey", "-algorithm", "RSA", "-pkeyopt", "rsa_keygen_bits:3072", "-out", key),
                     ("pkey", "-in", key, "-pubout", "-out", cls.path / "manager.pub")):
            result = run("openssl", *args)
            if result.returncode:
                raise RuntimeError(result.stderr.decode())
        elf = bytearray(128)
        elf[:7] = b"\x7fELF\x01\x01\x01"
        elf[16:20] = b"\x02\x00\x28\x00"
        plugin = cls.path / "plugin"
        plugin.mkdir()
        elf[16] = 3
        (plugin / "libNbtManager.so").write_bytes(elf)
        for name in ("NbtManager.manifest", "NbtManager.xml", "NbtManager_ALL_Texts.zip", "NbtManager_ALL_Images.zip"):
            (plugin / name).write_bytes(name.encode())
        elf[16] = 2
        for sequence in (1, 2):
            elf[-1] = sequence
            for name in ("launcher", "gui", "worker"):
                (cls.path / name).write_bytes(elf)
            result = run("python3", PACK, "--version", f"v{sequence}", "--sequence", sequence,
                         "--compat", "demo-1", "--key", key, "--output", cls.path / f"release-{sequence}",
                         "--launcher", cls.path / "launcher", "--gui", cls.path / "gui",
                         "--worker", cls.path / "worker", "--plugin-dir", plugin)
            if result.returncode:
                raise RuntimeError(result.stderr.decode())

    @classmethod
    def tearDownClass(cls):
        cls.assets.cleanup()

    def setUp(self):
        try:
            left, right = socket.socketpair()
        except PermissionError:
            self.skipTest("sandbox blocks local socket traffic")
        left.close()
        right.close()
        self.new_root()

    def new_root(self):
        self.tmp = scratch.Folder()
        self.addCleanup(self.cleanup, self.tmp)
        self.root = Path(self.tmp.name) / "managed"
        for part in ("apps", "data", "state/manager", "trust/apps", "trust/keys", "manager/slots/0",
                     "manager/slots/1"):
            (self.root / part).mkdir(parents=True, mode=0o700)
        for path in [self.root, *self.root.rglob("*")]:
            path.chmod(0o700)
        shutil.copyfile(self.path / "manager.pub", self.root / "trust/manager.pem")
        self.private("trust/manager.conf", "NBTMANAGERPROFILE1\ncompat=demo-1\n")
        (self.root / "trust/manager.pem").chmod(0o600)
        self.upload(1)
        result = run(STAGE, self.root, "initial")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.debug = self.root / "manager/debug.log"
        self.private("manager/debug.log", "")
        for app in GOOD:
            self.app(app)
        self.outside = Path(self.tmp.name) / "outside"  # not the manager's: never changed
        self.outside.write_text("NBTAPP1\ncompat=demo-1\n")

    @staticmethod
    def cleanup(tmp):
        for path in Path(tmp.name).rglob("*"):  # a folder a state closed
            if path.is_dir() and not path.is_symlink():
                path.chmod(0o700)
        tmp.cleanup()

    def private(self, name, text):
        path = self.root / name
        path.write_text(text)
        path.chmod(0o600)
        return path

    def upload(self, sequence):
        shutil.copyfile(self.path / f"release-{sequence}", self.root / "state/manager/release.upload")
        (self.root / "state/manager/release.upload").chmod(0o600)

    def app(self, name, profile=True, folders=True, record=RECORD):
        if folders:
            for part in (f"apps/{name}/bin", f"state/{name}", f"data/{name}"):
                (self.root / part).mkdir(parents=True, mode=0o700)
            (self.root / f"apps/{name}").chmod(0o700)
            if record is not None:
                self.private(f"state/{name}/installed", record)
        if profile:
            self.private(f"trust/apps/{name}.conf", "NBTAPP1\ncompat=demo-1\n")

    def crash_reports(self):
        return sorted(str(path.relative_to(self.root)) for path in self.root.rglob("crash.*"))

    def wait_for(self, predicate, timeout=12, what="the manager"):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if predicate():
                return
            time.sleep(0.05)
        self.fail(f"timed out waiting for {what}:\n{self.debug.read_text()}")

    def open_manager(self, stay=1.5, env=None):
        """`--open` with the real GUI and worker: ready, on its list, and still there after
        `stay` seconds, each process the first of its kind. The debug log."""
        hold = FakeHold(self.tmp.name).start()
        self.addCleanup(hold.stop)
        env = dict(os.environ, NBT_TEST_MANAGER_ROOT=str(self.root), NBT_TEST_MANAGER_GUI=str(GUI),
                   NBT_TEST_MANAGER_WORKER=str(DAEMON), **fake_layer_manager(self.tmp.name, bound_after=1),
                   **hold.env, **(env or {}))
        process = subprocess.Popen([LAUNCHER, "--open"], env=env, stdout=subprocess.DEVNULL,
                                   stderr=subprocess.DEVNULL)
        try:
            self.wait_for(lambda: process.poll() is not None or
                          ("GUI ready after" in self.debug.read_text() and
                           "screen loading -> apps" in self.debug.read_text()))
            time.sleep(stay)
            text = self.debug.read_text()
            self.assertIsNone(process.poll(), text)
            self.assertEqual((text.count("GUI started, pid"), text.count("worker started, pid")), (1, 1), text)
            self.assertNotIn("restart in", text)
        finally:
            if process.poll() is None:
                process.send_signal(signal.SIGTERM)
            process.wait(timeout=15)
            hold.stop()
        self.wait_for(self.closed, what="the GUI and the worker to end")
        return self.debug.read_text()

    def closed(self):
        """Nothing of the manager runs: its locks are free."""
        for name in ("manager/gui.lock", "state/manager/operation.lock"):
            with (self.root / name).open("r+") as lock:
                try:
                    fcntl.lockf(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
                except OSError:
                    return False
        return True

    def worker(self):
        """The real worker on a channel of the test's: (command, close)."""
        parent, child = socket.socketpair()
        parent.settimeout(8)
        process = subprocess.Popen([DAEMON, "--control-fd", str(child.fileno()), "--root", self.root],
                                   pass_fds=[child.fileno()], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        child.close()
        stream = parent.makefile("rb")

        def command(text):
            parent.sendall(text.encode() + b"\n")
            return stream.readline().decode().rstrip("\n")

        def close():
            """The GUI's way: its end closed, no QUIT. The worker's status and errors."""
            stream.close()
            parent.close()
            _, err = process.communicate(timeout=10)
            return process.returncode, err.decode()

        self.addCleanup(lambda: process.poll() is None and process.kill())
        self.assertEqual(command("HELLO 1"), "HELLO\t1")
        return command, close


class HostileRootTests(BadStateFixture):
    def check(self, listed, bad=None, phones=True, phone_rows=None, stay=1.5, env=None, before_worker=None):
        """The whole of it for the root as it stands. `listed`: what LIST names; `bad`: the
        application to uninstall; `phones`: whether a phone can be served at all."""
        text = self.open_manager(stay, env)
        self.assertEqual(self.crash_reports(), [], text)
        if before_worker:
            before_worker()
        command, close = self.worker()
        self.assertEqual(command("LIST").split("\t")[2:], listed)
        if phones:
            host = command("SESSION lo 0").split("\t")[1]
            phone = SoftwarePhone(self.tmp.name)
            phone.pair(command, host)
            status, body = phone.request(host, "GET", "/v1/apps")
            self.assertEqual(status, 200, body)
            rows = body.decode().splitlines()
            self.assertEqual(rows[0], f"APPS\t{len(listed)}")
            self.assertEqual([row.split("\t")[0] for row in rows[1:]], listed)
            for name, row in (phone_rows or {}).items():
                self.assertIn(f"{name}\t{row}", rows)
            self.assertEqual(command("CANCEL"), "OK")
        if bad:
            self.assertEqual(command(f"REMOVE {bad}"), "OK")
            self.assertFalse(os.path.lexists(self.root / f"trust/apps/{bad}.conf"))
            self.assertNotIn(bad, command("LIST").split("\t")[2:])
        for name in GOOD:  # the others are none the worse for it
            self.assertIn(name, command("LIST").split("\t")[2:])
        code, err = close()
        self.assertEqual(code, 0, err)
        # A manager update is always taken.
        self.upload(2)
        result = run(STAGE, self.root, "update")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertTrue((self.root / "manager/slots/1/release.nbtr").exists())
        self.assertEqual(self.crash_reports(), [])
        self.assertEqual(self.outside.read_text(), "NBTAPP1\ncompat=demo-1\n")
        return text

    def test_more_applications_than_the_list_holds(self):
        names = [f"n{index:02d}" for index in range(63)]  # with alpha and beta: 65
        for name in names:
            self.app(name)
        self.check(sorted(GOOD + names)[:64], bad="n62")
        self.assertIn("applications: 1 more than the 64 listed", self.debug.read_text())

    def unsafe_profile(self, make):
        self.app("zbad", profile=False)
        make(self.root / "trust/apps/zbad.conf")
        self.check(GOOD, bad="zbad")
        self.assertIn("applications: 1 left out, their profile is not the manager's own file (first: zbad",
                      self.debug.read_text())

    def test_a_profile_that_is_a_folder(self):
        def make(path):
            path.mkdir(mode=0o700)
            (path / "inside").write_text("x")
        self.unsafe_profile(make)

    def test_a_profile_that_is_a_symbolic_link(self):
        self.unsafe_profile(lambda path: path.symlink_to(self.outside))

    def test_a_profile_that_is_a_hard_link(self):
        self.unsafe_profile(lambda path: os.link(self.outside, path))

    def test_a_profile_anyone_may_write(self):
        def make(path):
            path.write_text("NBTAPP1\ncompat=demo-1\n")
            path.chmod(0o666)
        self.unsafe_profile(make)

    def test_a_profile_without_its_application(self):
        self.app("orphan", folders=False)
        self.check(sorted(GOOD + ["orphan"]), bad="orphan", phone_rows={"orphan": "unknown\t0\t0"})

    def test_installed_records_that_cannot_be_read(self):
        for case, record in (("empty", ""), ("truncated", RECORD[:40]), ("oversized", RECORD + "x" * 70000)):
            with self.subTest(record=case):
                self.new_root()
                self.app("zbad", record=record)
                self.check(GOOD + ["zbad"], bad="zbad", phone_rows={"zbad": "unknown\t0\t0", "alpha": "v1\t1\t0"})

    def test_an_interrupted_update_left_behind(self):
        self.app("zbad")
        self.private("state/zbad/journal", "interrupted")
        self.check(GOOD + ["zbad"], bad="zbad")

    def test_settings_files_that_are_no_settings(self):
        (self.root / "data/manager").mkdir(mode=0o700)
        self.private("data/manager/settings", "\x00\xff not settings\n" * 300)
        self.private("data/alpha/settings", "garbage\n")
        self.check(GOOD)

    def test_a_phones_folder_others_may_write(self):
        (self.root / "trust/phones").mkdir(mode=0o777)
        (self.root / "trust/phones").chmod(0o777)
        text = self.check(GOOD, phones=False)
        self.assertIn("phones: unavailable, the phones folder or the sync file cannot be used", text)
        # Put right, phones are served again without closing the manager.
        command, close = self.worker()
        self.assertEqual(command("PHONE OPEN"), "ERR phones")
        self.assertEqual(command("PHONE STATUS"), "PHONE\tnone\tlink=none")
        (self.root / "trust/phones").chmod(0o700)
        self.wait_for(lambda: "phones: available again" in self.debug.read_text(), timeout=15, what="the phones")
        self.assertEqual(command("PHONE OPEN"), "OK")
        self.assertEqual(close()[0], 0)

    @unittest.skipIf(os.geteuid() == 0, "root writes anywhere")
    def test_a_restart_count_that_cannot_be_cleared(self):
        self.open_manager(stay=0.2)  # a manager that ran: its files are there
        self.debug.write_text("")
        for index in range(3):
            self.assertEqual(run(STORE, self.root, "restart", 1, 1000 + index).returncode, 0)
        state = self.root / "state/manager"
        state.chmod(0o500)  # as a full disk: no new file, so no new record of the count
        text = self.check(GOOD, before_worker=lambda: state.chmod(0o700))
        self.assertIn("restart count kept: manager restart reset failed", text)


class WorkerExitTests(BadStateFixture):
    """The worker's status says how it ended: 0 when the GUI closed its channel, as every
    session ends (it was always 1, "control channel closed" for a failure too)."""

    def test_the_gui_closing_its_channel_is_no_failure(self):
        command, close = self.worker()
        self.assertEqual(command("LIST"), "APPS\t2\talpha\tbeta")
        self.assertEqual(close(), (0, ""))
        self.assertIn("exit (control channel closed)", self.debug.read_text())
        self.assertNotIn("failed", self.debug.read_text())
        # Under the launcher, with a GUI that closes: no crash report, no restart.
        gui = Path(self.tmp.name) / "gui-closes"
        gui.write_text("#!/usr/bin/python3\nimport fcntl, os, time\n"
                       "fcntl.lockf(4, fcntl.LOCK_SH | fcntl.LOCK_NB)\n"
                       "for _ in range(5):\n    os.write(3, b'R')\n    time.sleep(0.2)\n")
        gui.chmod(0o700)
        self.debug.write_text("")
        env = dict(os.environ, NBT_TEST_MANAGER_ROOT=str(self.root), NBT_TEST_MANAGER_GUI=str(gui),
                   NBT_TEST_MANAGER_WORKER=str(DAEMON), **fake_layer_manager(self.tmp.name, bound_after=1))
        result = run(LAUNCHER, "--open", env=env)
        text = self.debug.read_text()
        self.assertEqual(result.returncode, 0, text)
        self.assertIn("worker exited with status 0", text)
        self.assertIn("manager closed", text)
        self.assertEqual(self.crash_reports(), [])

    def test_a_worker_that_fails_names_its_cause(self):
        parent, child = socket.socketpair()
        process = subprocess.Popen([DAEMON, "--control-fd", str(child.fileno()), "--root", self.root],
                                   pass_fds=[child.fileno()], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        child.close()
        parent.sendall(b"HELLO 1\nLIST\n\x01\n")  # no command: the channel itself is broken
        _, err = process.communicate(timeout=10)
        parent.close()
        self.assertEqual(process.returncode, 1)
        self.assertIn("invalid control byte", err.decode())
        self.assertIn("exit (failed: invalid control byte, errno 22), status 1", self.debug.read_text())


if __name__ == "__main__":
    unittest.main()
