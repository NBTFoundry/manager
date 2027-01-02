# SPDX-License-Identifier: MPL-2.0
import os
import fcntl
import hashlib
import json
from pathlib import Path
import re
import shutil
import signal
import subprocess
import tempfile
import threading
import time
import unittest
from unittest import mock

import scratch

ROOT = Path(__file__).resolve().parents[1]
BUILD = Path(os.environ.get("NBT_BUILD_DIR", ROOT / "build"))
STAGE = BUILD / "manager-stage-probe"
SETUP = BUILD / "manager-setup-probe"
PLUGIN = BUILD / "manager-plugin-probe"
PLUGIN_SWAP = BUILD / "manager-plugin-swap-probe"
STORE = BUILD / "manager-store-probe"
PACK = ROOT / "tools/package_release.py"
LAUNCHER = BUILD / "launcher-host"
GUI = BUILD / "manager-gui-host"


def run(*args, env=None):
    return subprocess.run([str(arg) for arg in args], env=env, capture_output=True, check=False)


class ManagerStageTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.assets = tempfile.TemporaryDirectory()
        cls.path = Path(cls.assets.name)
        for name in ("manager", "other"):
            key = cls.path / (name + ".pem")
            result = run("openssl", "genpkey", "-algorithm", "RSA", "-pkeyopt", "rsa_keygen_bits:3072", "-out", key)
            if result.returncode:
                raise RuntimeError(result.stderr.decode())
            result = run("openssl", "pkey", "-in", key, "-pubout", "-out", cls.path / (name + ".pub"))
            if result.returncode:
                raise RuntimeError(result.stderr.decode())
        elf = bytearray(128)
        elf[:7] = b"\x7fELF\x01\x01\x01"
        elf[16:20] = b"\x02\x00\x28\x00"
        (cls.path / "launcher").write_bytes(elf)
        plugin = cls.path / "plugin"
        plugin.mkdir()
        elf[16] = 3
        (plugin / "libNbtManager.so").write_bytes(elf)
        for name in ("NbtManager.manifest", "NbtManager.xml", "NbtManager_ALL_Texts.zip", "NbtManager_ALL_Images.zip"):
            (plugin / name).write_bytes(name.encode())
        for sequence, signer in ((1, "manager"), (2, "manager"), (3, "other")):
            elf[16] = 2
            elf[-1] = sequence
            for name in ("gui", "worker"):
                (cls.path / name).write_bytes(elf)
                (cls.path / f"{name}-{sequence}").write_bytes(elf)
            result = run("python3", PACK, "--version", f"v{sequence}", "--sequence", sequence,
                         "--compat", "demo-1", "--key", cls.path / (signer + ".pem"),
                         "--output", cls.path / f"release-{sequence}", "--launcher", cls.path / "launcher",
                         "--gui", cls.path / "gui", "--worker", cls.path / "worker", "--plugin-dir", plugin)
            if result.returncode:
                raise RuntimeError(result.stderr.decode())

    @classmethod
    def tearDownClass(cls):
        cls.assets.cleanup()

    def setUp(self):
        self.tmp = scratch.Folder()
        self.root = Path(self.tmp.name) / "managed"
        for path in ("data", "state/manager", "trust/apps", "manager/slots/0", "manager/slots/1"):
            (self.root / path).mkdir(parents=True, mode=0o700)
        for path in [self.root, *self.root.rglob("*")]:
            if path.is_dir():
                path.chmod(0o700)
        shutil.copyfile(self.path / "manager.pub", self.root / "trust/manager.pem")
        (self.root / "trust/manager.conf").write_text("NBTMANAGERPROFILE1\ncompat=demo-1\n")
        (self.root / "trust/manager.pem").chmod(0o600)
        (self.root / "trust/manager.conf").chmod(0o600)
        self.victim = Path(self.tmp.name) / "oem"
        self.victim.write_text("unchanged")

    def tearDown(self):
        self.tmp.cleanup()

    def upload(self, sequence):
        shutil.copyfile(self.path / f"release-{sequence}", self.root / "state/manager/release.upload")
        (self.root / "state/manager/release.upload").chmod(0o600)

    def stage(self, action, fault=None, error=None):
        env = dict(os.environ)
        if fault:
            env["NBT_MANAGER_STAGE_FAULT"] = fault
        if error:
            env["NBT_MANAGER_STAGE_ERROR"] = error
        return run(STAGE, self.root, action, env=env)

    def state(self):
        # The launcher under test holds the state's lock while it writes a transition
        # and syncs it, and a load does not wait: only that answer (3) is asked again.
        deadline = time.monotonic() + 5
        result = run(STORE, self.root, "load", 1)
        while result.returncode == 3 and time.monotonic() < deadline:
            time.sleep(0.02)
            result = run(STORE, self.root, "load", 1)
        self.assertEqual(result.returncode, 0, result.stderr)
        return dict(line.split("=", 1) for line in result.stdout.decode().splitlines()[1:])

    def baseline(self):
        self.upload(1)
        result = self.stage("initial")
        self.assertEqual(result.returncode, 0, result.stderr)

    def bridge_app(self, version="1.0", uses="", optional=""):
        for part in ("apps/test/bin", "state/test"):
            (self.root / part).mkdir(parents=True, mode=0o700)
        (self.root / "apps/test").chmod(0o700)
        (self.root / "apps").chmod(0o700)
        record = ("NBTSTATE2\nsequence=00000000000000000001\nhighwater=00000000000000000001\n"
                  "version=v1\nsha256=" + "1" * 64 + f"\nbridge={version}\nbridge-uses={uses}\nbridge-optional={optional}\n")
        for name, text in (("state/test/installed", record), ("trust/apps/test.conf", "NBTAPP1\ncompat=demo-1\n")):
            (self.root / name).write_text(text)
            (self.root / name).chmod(0o600)

    def bridge_release(self, sequence, *options):
        output = Path(self.tmp.name) / f"bridge-{sequence}.nbtr"
        result = run("python3", PACK, "--version", f"v{sequence}", "--sequence", sequence,
                     "--compat", "demo-1", "--key", self.path / "manager.pem", "--output", output,
                     "--launcher", self.path / "launcher", "--gui", self.path / "gui", "--worker", self.path / "worker",
                     "--plugin-dir", self.path / "plugin", *options)
        self.assertEqual(result.returncode, 0, result.stderr)
        shutil.copyfile(output, self.root / "state/manager/release.upload")
        (self.root / "state/manager/release.upload").chmod(0o600)
        return output.read_bytes()

    def test_manager_update_names_an_application_it_disables(self):
        # Not refused: the new release disables the application until it is updated.
        self.baseline()
        self.bridge_app(optional="show")
        self.bridge_release(2, "--no-bridge")
        result = self.stage("update")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn(b"Disabled until updated: test: needs bridge 1.0; this manager does not serve that major",
                      result.stderr)
        self.assertEqual(self.state()["phase"], "pending")
        self.assertTrue((self.root / "manager/slots/1/release.nbtr").exists())
        self.bridge_release(3)  # the current provider grants the optional show
        result = self.stage("update")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertNotIn(b"Disabled", result.stderr)
        self.assertEqual(self.state()["phase"], "pending")

    def test_runner_is_staged_with_its_slot_and_verified(self):
        # NBTRLS3: the release's runner becomes the slot's runner, checked with it.
        runner = Path(self.tmp.name) / "nbt-runner"
        runner.write_bytes((self.path / "gui").read_bytes() + b"runner")
        self.bridge_release(1, "--component", f"runner={runner}")
        result = self.stage("initial")
        self.assertEqual(result.returncode, 0, result.stderr)
        staged = self.root / "manager/slots/0/runner"
        self.assertEqual(staged.read_bytes(), runner.read_bytes())
        self.assertEqual(staged.stat().st_mode & 0o777, 0o700)
        staged.write_bytes(staged.read_bytes() + b"x")
        self.upload(2)
        result = self.stage("update")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn(b"current manager slot failed verification", result.stderr)
        self.assertFalse((self.root / "manager/slots/1/release.nbtr").exists())

    def test_release_without_runner_leaves_no_runner_in_its_slot(self):
        runner = Path(self.tmp.name) / "nbt-runner"
        runner.write_bytes((self.path / "gui").read_bytes() + b"runner")
        self.bridge_release(1, "--component", f"runner={runner}")
        self.assertEqual(self.stage("initial").returncode, 0)
        self.upload(2)
        self.assertEqual(self.stage("update").returncode, 0)
        self.assertFalse((self.root / "manager/slots/1/runner").exists())
        self.assertTrue((self.root / "manager/slots/0/runner").exists())

    def test_pending_manager_activation_blocks_new_app_dependencies(self):
        self.baseline()
        (self.root / "trust/keys").mkdir(mode=0o700)
        self.bridge_app()
        self.bridge_release(2)
        self.assertEqual(self.stage("update").returncode, 0)
        before = (self.root / "state/test/installed").read_bytes()
        # Provisioning must refuse before publishing a new profile.
        source = Path(self.tmp.name) / "app"
        source.write_bytes((self.path / "gui").read_bytes())
        package = Path(self.tmp.name) / "app.nbt"
        result = run("python3", ROOT / "tools/package.py", "--app", "other", "--version", "v1",
                     "--sequence", "1", "--compat", "demo-1", "--key", self.path / "manager.pem",
                     "--output", package, source)
        self.assertEqual(result.returncode, 0, result.stderr)
        key, payload = (self.path / "manager.pub").read_bytes(), package.read_bytes()
        env = dict(os.environ, NBT_TEST_MANAGER_ROOT=str(self.root))
        result = subprocess.run([LAUNCHER, "--provision-app", "other", "demo-1", str(len(key)), str(len(payload)),
                                 hashlib.sha256(payload).hexdigest()], input=key + payload, env=env, capture_output=True)
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertIn(b"manager update awaiting confirmation", result.stderr)
        self.assertFalse((self.root / "trust/apps/other.conf").exists())
        self.assertEqual((self.root / "state/test/installed").read_bytes(), before)

    def test_provisioning_uses_the_active_signed_manager_bridge(self):
        # The package below is signed with the manager key, the apps key here.
        self.enterContext(mock.patch.dict(os.environ, {"NBT_TEST_APPS_KEY": str(self.path / "manager.pub")}))
        self.baseline()
        (self.root / "trust/keys").mkdir(mode=0o700)
        (self.root / "apps").mkdir(mode=0o700)
        source = Path(self.tmp.name) / "app"
        source.write_bytes((self.path / "gui").read_bytes())
        package = Path(self.tmp.name) / "app.nbt"
        env = dict(os.environ, NBT_TEST_MANAGER_ROOT=str(self.root))

        def provision(bridge):
            package.unlink(missing_ok=True)
            result = run("python3", ROOT / "tools/package.py", "--app", "test", "--version", "v1", "--sequence", "1",
                         "--compat", "demo-1", "--key", self.path / "manager.pem", "--output", package,
                         "--bridge", bridge, "--bridge-optional", "show", source)
            self.assertEqual(result.returncode, 0, result.stderr)
            key, payload = (self.path / "manager.pub").read_bytes(), package.read_bytes()
            return subprocess.run([LAUNCHER, "--provision-app", "test", "demo-1", str(len(key)), str(len(payload)),
                                   hashlib.sha256(payload).hexdigest()], input=key + payload, env=env,
                                  capture_output=True), payload

        # The release lines cannot state the oldest version this manager runs; the launcher adds it.
        result, _ = provision("1.4")
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertIn(b"declares bridge 1.4; this manager runs 1.5 and later", result.stderr)
        self.assertFalse((self.root / "trust/apps/test.conf").exists())
        result, payload = provision("1.5")
        self.assertEqual(result.returncode, 0, result.stderr)
        record = (self.root / "state/test/installed").read_text()
        self.assertTrue(record.startswith("NBTSTATE2\n"))
        self.assertIn("bridge=1.5\nbridge-uses=\nbridge-optional=show\n", record)
        (self.root / "state/test/upload").write_bytes(payload)
        (self.root / "state/test/upload").chmod(0o600)
        self.bridge_release(2)
        self.assertEqual(self.stage("update").returncode, 0)
        result = run(BUILD / "transaction-probe", self.root, "test", "begin")
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertIn(b"manager update or recovery in progress", result.stderr)
        self.assertEqual((self.root / "state/test/installed").read_text(), record)

    def test_manager_update_checks_required_capabilities_and_minor(self):
        self.baseline()
        self.bridge_app(version="1.2", uses="show")
        self.bridge_release(2, "--bridge", "1.1|show")
        result = self.stage("update")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn(b"Disabled until updated: test: needs bridge 1.2", result.stderr)
        self.bridge_release(3, "--bridge", "1.3|status")
        result = self.stage("update")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn(b"Disabled until updated: test: needs show", result.stderr)
        self.bridge_release(4, "--bridge", "1.3|show", "--bridge", "2.0|")
        result = self.stage("update")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertNotIn(b"Disabled", result.stderr)

    def test_explicit_manager_recovery_warns_about_bridge_dependencies(self):
        self.bridge_release(5)
        self.assertEqual(self.stage("initial").returncode, 0)
        self.bridge_app(uses="status")
        self.bridge_release(1, "--no-bridge")
        result = self.stage("recovery")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn(b"Recovery warning: test:", result.stderr)
        self.assertEqual(self.state()["phase"], "pending")
        self.assertEqual(int(self.state()["highwater"]), 5)

    def test_manager_stage_names_a_leftover_app_transaction_and_an_unsafe_record(self):
        # Neither refuses the update (NBTFoundry/manager#18: one application's files kept
        # the fixed manager out); only an application being updated right now does.
        self.baseline()
        self.bridge_app()
        self.bridge_release(2)
        holder = subprocess.Popen(["python3", "-c", "import fcntl, sys, time\n"
                                   "f = open(sys.argv[1], 'a+b')\nfcntl.lockf(f, fcntl.LOCK_EX)\n"
                                   "print('locked', flush=True)\ntime.sleep(60)\n",
                                   self.root / "state/test/lock"], stdout=subprocess.PIPE)
        try:
            self.assertEqual(holder.stdout.readline(), b"locked\n")
            (self.root / "state/test/lock").chmod(0o600)
            result = self.stage("update")
            self.assertEqual(result.returncode, 1)
            self.assertIn(b"test: application update or recovery in progress", result.stderr)
            self.assertEqual(self.state()["phase"], "stable")
        finally:
            holder.kill()
            holder.wait()
            holder.stdout.close()
        journal = self.root / "state/test/journal"
        journal.write_text("interrupted")
        journal.chmod(0o600)
        result = self.stage("update")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn(b"Not checked: test: an interrupted update is left", result.stderr)
        self.assertEqual(journal.read_text(), "interrupted")  # its own recovery's, untouched
        self.assertEqual(self.state()["phase"], "pending")
        self.assertEqual(run(STORE, self.root, "rollback", 1).returncode, 0)
        journal.unlink()
        record = self.root / "state/test/installed"
        victim = self.victim.read_bytes()
        record.unlink()
        record.symlink_to(self.victim)
        result = self.stage("update")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn(b"Not checked: test: invalid installed record", result.stderr)
        self.assertEqual(self.victim.read_bytes(), victim)
        self.assertEqual(self.state()["phase"], "pending")

    def test_initial_activation_retry_requires_complete_verified_slot(self):
        self.upload(1)
        result = self.stage("initial", "slot-synced")
        self.assertEqual(result.returncode, 91)
        gui = self.root / "manager/slots/0/gui"
        original = gui.read_bytes()
        gui.write_bytes(b"corrupted")
        self.assertNotEqual(self.stage("initial").returncode, 0)
        self.assertFalse((self.root / "state/manager/activation").exists())
        self.assertEqual(gui.read_bytes(), b"corrupted")
        self.assertEqual(self.victim.read_text(), "unchanged")
        gui.write_bytes(original)
        self.assertEqual(self.stage("initial").returncode, 0)
        self.assertEqual(self.state()["slot"], "0")

    def test_initial_activation_record_interruption_can_be_retried(self):
        self.upload(1)
        for fault in ("created", "written", "synced"):
            with self.subTest(fault=fault), scratch.Folder() as directory:
                original_root = self.root
                self.root = Path(directory) / "managed"
                shutil.copytree(original_root, self.root)
                env = dict(os.environ, NBT_MANAGER_STATE_FAULT=fault)
                self.assertEqual(run(STAGE, self.root, "initial", env=env).returncode, 91)
                self.assertTrue((self.root / "state/manager/activation.next").exists())
                self.assertEqual(self.stage("initial").returncode, 0)
                self.assertEqual(self.state()["slot"], "0")
                self.assertFalse((self.root / "state/manager/activation.next").exists())
                self.root = original_root

    def test_signed_plugin_registration_preserves_oem_and_is_idempotent(self):
        hmi = Path(self.tmp.name) / "hmi"
        (hmi / "Plugins/OEM").mkdir(parents=True, mode=0o700)
        hmi.chmod(0o700)
        (hmi / "Plugins").chmod(0o700)
        (hmi / "Plugins/OEM/keep").write_text("original")
        args = (PLUGIN, hmi, self.path / "release-1", self.path / "manager.pub", "demo-1")
        result = run(*args)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(run(*args).returncode, 0)
        target = hmi / "Plugins/NbtManager"
        self.assertEqual((target / "libNbtManager.so").read_bytes(), (self.path / "plugin/libNbtManager.so").read_bytes())
        self.assertEqual((target / "NbtManager.xml").read_bytes(), (self.path / "plugin/NbtManager.xml").read_bytes())
        self.assertEqual((hmi / "Plugins/OEM/keep").read_text(), "original")
        self.assertEqual(self.victim.read_text(), "unchanged")

    def test_plugin_registration_retries_interrupted_file_writes(self):
        for fault in [f"{phase}-{index}" for phase in ("created", "written", "synced") for index in range(5)] + ["published-0"]:
            with self.subTest(fault=fault), scratch.Folder() as directory:
                hmi = Path(directory) / "hmi"
                hmi.mkdir(mode=0o700)
                args = (PLUGIN, hmi, self.path / "release-1", self.path / "manager.pub", "demo-1")
                self.assertEqual(run(*args, env=dict(os.environ, NBT_HMI_SETUP_FAULT=fault)).returncode, 91)
                result = run(*args)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertTrue((hmi / "Plugins/NbtManager/NbtManager.manifest").is_file())

    def test_plugin_registration_recovers_interrupted_directory_publish(self):
        for fault in ("chmod", "synced", "renamed"):
            with self.subTest(fault=fault), scratch.Folder() as directory:
                hmi = Path(directory) / "hmi"
                hmi.mkdir(mode=0o700)
                args = (PLUGIN, hmi, self.path / "release-1", self.path / "manager.pub", "demo-1")
                self.assertEqual(run(*args, env=dict(os.environ, NBT_HMI_FS_FAULT=fault)).returncode, 91)
                result = run(*args)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertTrue((hmi / "Plugins/NbtManager/NbtManager.manifest").is_file())

    def test_plugin_registration_refuses_conflicts_and_symlinks(self):
        hmi = Path(self.tmp.name) / "hmi"
        hmi.mkdir(mode=0o700)
        args = (PLUGIN, hmi, self.path / "release-1", self.path / "manager.pub", "demo-1")
        self.assertEqual(run(*args, env=dict(os.environ, NBT_HMI_SETUP_FAULT="created-0")).returncode, 91)
        temporary = hmi / "Plugins/.NbtManager.setup"
        (temporary / "libNbtManager.so").unlink()
        (temporary / "libNbtManager.so").symlink_to(self.victim)
        self.assertNotEqual(run(*args).returncode, 0)
        self.assertEqual(self.victim.read_text(), "unchanged")
        (temporary / "libNbtManager.so").unlink()
        (temporary / "extra").write_text("user data")
        self.assertNotEqual(run(*args).returncode, 0)
        self.assertEqual((temporary / "extra").read_text(), "user data")
        self.assertFalse((hmi / "Plugins/NbtManager").exists())

    def test_plugin_rejects_release_change_after_preflight(self):
        hmi = Path(self.tmp.name) / "hmi"
        hmi.mkdir(mode=0o700)
        result = run(PLUGIN_SWAP, hmi, self.path / "release-1", self.path / "release-2", self.path / "manager.pub")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertFalse((hmi / "Plugins").exists())
        self.assertEqual(self.victim.read_text(), "unchanged")

    def test_plugin_registration_refuses_existing_modified_plugin(self):
        hmi = Path(self.tmp.name) / "hmi"
        hmi.mkdir(mode=0o700)
        args = (PLUGIN, hmi, self.path / "release-1", self.path / "manager.pub", "demo-1")
        self.assertEqual(run(*args).returncode, 0)
        manifest = hmi / "Plugins/NbtManager/NbtManager.manifest"
        manifest.write_text("changed")
        self.assertNotEqual(run(*args).returncode, 0)
        self.assertEqual(manifest.read_text(), "changed")

    def test_bootstrap_stream_is_verified_before_root_creation(self):
        self.root = Path(self.tmp.name) / "bootstrap-managed"
        release = (self.path / "release-1").read_bytes()
        key = (self.path / "manager.pub").read_bytes()
        digest = hashlib.sha256(release).hexdigest()
        args = [LAUNCHER, "--bootstrap-manager", str(len(key)), str(len(release)), "demo-1", digest]
        hmi = Path(self.tmp.name) / "hmi"
        hmi.mkdir(mode=0o700)
        env = dict(os.environ, NBT_TEST_MANAGER_ROOT=str(self.root), NBT_TEST_HMI_ROOT=str(hmi))
        for payload in (key + release[:-1], key + release + b"extra", key + release[:-1] + bytes([release[-1] ^ 1])):
            result = subprocess.run(args, input=payload, capture_output=True, env=env)
            self.assertNotEqual(result.returncode, 0)
            self.assertFalse(self.root.exists())
        result = subprocess.run(args, input=key + release, capture_output=True,
                                env=dict(env, NBT_TEST_SETUP_NO_SPACE="1"))
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse(self.root.exists())
        result = subprocess.run(args, input=key + release, capture_output=True,
                                env=dict(env, NBT_TEST_HMI_NO_SPACE="1"))
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse(self.root.exists())
        result = subprocess.run(args, input=key + release, capture_output=True, env=env)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout, b"INSTALLED\n")
        self.assertTrue((hmi / "Plugins/NbtManager/NbtManager.manifest").is_file())
        self.assertEqual(self.state()["slot"], "0")
        # Installed again: a plugin that iDrive's crashes had turned off works again.
        crashes = self.root / "state/manager/idrive-start"
        crashes.write_text("v1 3 0 3 6 42\n")
        self.assertEqual(subprocess.run(args, input=key + release, capture_output=True, env=env).returncode, 0)
        self.assertFalse(crashes.exists())
        self.assertEqual(self.victim.read_text(), "unchanged")

    def test_bootstrap_accepts_the_cars_folder_modes_and_names_refusals(self):
        """The car's /opt/hmi/ID5/data/ro is root:root 0775 (dev9 failed on it)."""
        release = (self.path / "release-1").read_bytes()
        key = (self.path / "manager.pub").read_bytes()
        args = [LAUNCHER, "--bootstrap-manager", str(len(key)), str(len(release)), "demo-1",
                hashlib.sha256(release).hexdigest()]
        for mode, trusted, reason in ((0o775, False, b"HMI layout: plugin folder writable by other users\n"),
                                      (0o757, True, b"HMI layout: plugin folder writable by other users\n"),
                                      (0o775, True, None), (0o755, False, None)):
            with self.subTest(mode=oct(mode), trusted=trusted), scratch.Folder() as directory:
                self.root = Path(directory) / "managed"
                hmi = Path(directory) / "hmi"
                hmi.mkdir()
                hmi.chmod(mode)
                env = dict(os.environ, NBT_TEST_MANAGER_ROOT=str(self.root), NBT_TEST_HMI_ROOT=str(hmi))
                if trusted:
                    env["NBT_TEST_HMI_TRUSTED_GID"] = str(os.getgid())
                result = subprocess.run(args, input=key + release, capture_output=True, env=env)
                if reason:
                    self.assertEqual((result.returncode, result.stderr), (1, reason))
                    self.assertFalse(self.root.exists())
                else:
                    self.assertEqual(result.returncode, 0, result.stderr)
                    self.assertEqual(result.stdout, b"INSTALLED\n")
        with scratch.Folder() as directory:
            self.root = Path(directory) / "managed"
            result = subprocess.run(args, input=key + release, capture_output=True,
                                    env=dict(os.environ, NBT_TEST_MANAGER_ROOT=str(self.root),
                                             NBT_TEST_HMI_ROOT=str(Path(directory) / "missing")))
            self.assertEqual(result.stderr, b"HMI layout: plugin folder missing\n")

    def test_bootstrap_accepts_the_cars_var_opt_mode_and_names_refusals(self):
        """The car's /var/opt, the managed root's parent, is root:root 0775 (dev13 failed on it)."""
        release = (self.path / "release-1").read_bytes()
        key = (self.path / "manager.pub").read_bytes()
        args = [LAUNCHER, "--bootstrap-manager", str(len(key)), str(len(release)), "demo-1",
                hashlib.sha256(release).hexdigest()]
        refused = b"manager storage: parent folder writable by other users\n"
        for mode, trusted, reason in ((0o775, False, refused), (0o757, True, refused),
                                      (0o775, True, None), (0o755, False, None)):
            with self.subTest(mode=oct(mode), trusted=trusted), scratch.Folder() as directory:
                parent = Path(directory) / "var-opt"
                parent.mkdir()
                parent.chmod(mode)
                self.root = parent / "nbt-manager"
                hmi = Path(directory) / "hmi"
                hmi.mkdir(mode=0o755)
                env = dict(os.environ, NBT_TEST_MANAGER_ROOT=str(self.root), NBT_TEST_HMI_ROOT=str(hmi))
                if trusted:
                    env["NBT_TEST_HMI_TRUSTED_GID"] = str(os.getgid())
                result = subprocess.run(args, input=key + release, capture_output=True, env=env)
                if reason:
                    self.assertEqual((result.returncode, result.stderr), (1, reason))
                    self.assertFalse(self.root.exists())
                else:
                    self.assertEqual(result.returncode, 0, result.stderr)
                    self.assertEqual(result.stdout, b"INSTALLED\n")
                    self.assertEqual(self.state()["slot"], "0")

    def test_bootstrap_checks_hmi_conflict_before_creating_manager_root(self):
        self.root = Path(self.tmp.name) / "bootstrap-managed"
        hmi = Path(self.tmp.name) / "hmi"
        hmi.mkdir(mode=0o700)
        (hmi / "Plugins").symlink_to(self.victim.parent, target_is_directory=True)
        release = (self.path / "release-1").read_bytes()
        key = (self.path / "manager.pub").read_bytes()
        args = [LAUNCHER, "--bootstrap-manager", str(len(key)), str(len(release)), "demo-1", hashlib.sha256(release).hexdigest()]
        result = subprocess.run(args, input=key + release, capture_output=True,
                                env=dict(os.environ, NBT_TEST_MANAGER_ROOT=str(self.root), NBT_TEST_HMI_ROOT=str(hmi)))
        self.assertEqual((result.returncode, result.stderr),
                         (1, b"HMI layout: Plugins is a symbolic link\n"))
        self.assertFalse(self.root.exists())
        self.assertEqual(self.victim.read_text(), "unchanged")

    def test_bootstrap_tightens_permissive_plugins_directory(self):
        release = (self.path / "release-1").read_bytes()
        key = (self.path / "manager.pub").read_bytes()
        args = [LAUNCHER, "--bootstrap-manager", str(len(key)), str(len(release)), "demo-1",
                hashlib.sha256(release).hexdigest()]
        gid = os.getgid()

        for label, mode, trusted in (("world-writable Plugins", 0o777, True),
                                     ("group-writable Plugins without trusted gid", 0o775, False)):
            with self.subTest(label), scratch.Folder() as directory:
                self.root = Path(directory) / "managed"
                hmi = Path(directory) / "hmi"
                hmi.mkdir(mode=0o755)
                (hmi / "Plugins/NbtAad").mkdir(parents=True)
                (hmi / "Plugins/NbtAad/keep.txt").write_text("aad")
                (hmi / "Plugins").chmod(mode)
                env = dict(os.environ, NBT_TEST_MANAGER_ROOT=str(self.root),
                           NBT_TEST_HMI_ROOT=str(hmi))
                if trusted:
                    env["NBT_TEST_HMI_TRUSTED_GID"] = str(gid)
                result = subprocess.run(args, input=key + release, capture_output=True, env=env)
                self.assertEqual((result.returncode, result.stdout), (0, b"INSTALLED\n"), result.stderr)
                self.assertEqual((hmi / "Plugins").stat().st_mode & 0o777, 0o755)
                self.assertEqual((hmi / "Plugins/NbtAad/keep.txt").read_text(), "aad")

    def test_bootstrap_names_unsafe_plugins_directory_reasons(self):
        release = (self.path / "release-1").read_bytes()
        key = (self.path / "manager.pub").read_bytes()
        args = [LAUNCHER, "--bootstrap-manager", str(len(key)), str(len(release)), "demo-1",
                hashlib.sha256(release).hexdigest()]
        gid = os.getgid()

        with self.subTest("world-writable Plugins/NbtManager"):
            with scratch.Folder() as directory:
                self.root = Path(directory) / "managed"
                hmi = Path(directory) / "hmi"
                (hmi / "Plugins/NbtManager").mkdir(parents=True)
                hmi.chmod(0o755)
                (hmi / "Plugins").chmod(0o755)
                (hmi / "Plugins/NbtManager").chmod(0o777)
                env = dict(os.environ, NBT_TEST_MANAGER_ROOT=str(self.root),
                           NBT_TEST_HMI_ROOT=str(hmi), NBT_TEST_HMI_TRUSTED_GID=str(gid))
                result = subprocess.run(args, input=key + release, capture_output=True, env=env)
                self.assertEqual(
                    (result.returncode, result.stderr),
                    (1, f"HMI layout: Plugins/NbtManager writable by other users (mode 0777, gid {gid})\n".encode()),
                )
                self.assertFalse(self.root.exists())

        with self.subTest("group-writable Plugins/NbtManager without trusted gid"):
            with scratch.Folder() as directory:
                self.root = Path(directory) / "managed"
                hmi = Path(directory) / "hmi"
                (hmi / "Plugins/NbtManager").mkdir(parents=True)
                hmi.chmod(0o755)
                (hmi / "Plugins").chmod(0o755)
                (hmi / "Plugins/NbtManager").chmod(0o775)
                env = dict(os.environ, NBT_TEST_MANAGER_ROOT=str(self.root),
                           NBT_TEST_HMI_ROOT=str(hmi))
                result = subprocess.run(args, input=key + release, capture_output=True, env=env)
                self.assertEqual(
                    (result.returncode, result.stderr),
                    (1, f"HMI layout: Plugins/NbtManager writable by other users (mode 0775, gid {gid})\n".encode()),
                )
                self.assertFalse(self.root.exists())

        with self.subTest("non-directory Plugins"):
            with scratch.Folder() as directory:
                self.root = Path(directory) / "managed"
                hmi = Path(directory) / "hmi"
                hmi.mkdir(mode=0o755)
                (hmi / "Plugins").write_text("not a dir")
                (hmi / "Plugins").chmod(0o644)
                env = dict(os.environ, NBT_TEST_MANAGER_ROOT=str(self.root),
                           NBT_TEST_HMI_ROOT=str(hmi))
                result = subprocess.run(args, input=key + release, capture_output=True, env=env)
                self.assertEqual(
                    (result.returncode, result.stderr),
                    (1, b"HMI layout: Plugins is not a directory (mode 0644)\n"),
                )
                self.assertFalse(self.root.exists())

        with self.subTest("unexpected file inside NbtManager"):
            with scratch.Folder() as directory:
                self.root = Path(directory) / "managed"
                hmi = Path(directory) / "hmi"
                (hmi / "Plugins/NbtManager").mkdir(parents=True)
                (hmi / "Plugins/NbtManager/extra.txt").write_text("x")
                for p in (hmi, hmi / "Plugins", hmi / "Plugins/NbtManager"):
                    p.chmod(0o755)
                env = dict(os.environ, NBT_TEST_MANAGER_ROOT=str(self.root),
                           NBT_TEST_HMI_ROOT=str(hmi))
                result = subprocess.run(args, input=key + release, capture_output=True, env=env)
                self.assertEqual(
                    (result.returncode, result.stderr),
                    (1, b"HMI layout: unexpected file in Plugins/NbtManager\n"),
                )
                self.assertFalse(self.root.exists())

        with self.subTest("symlinked .NbtManager.setup"):
            with scratch.Folder() as directory:
                self.root = Path(directory) / "managed"
                hmi = Path(directory) / "hmi"
                (hmi / "Plugins").mkdir(parents=True)
                hmi.chmod(0o755)
                (hmi / "Plugins").chmod(0o755)
                (hmi / "Plugins/.NbtManager.setup").symlink_to(
                    self.victim.parent, target_is_directory=True
                )
                env = dict(os.environ, NBT_TEST_MANAGER_ROOT=str(self.root),
                           NBT_TEST_HMI_ROOT=str(hmi))
                result = subprocess.run(args, input=key + release, capture_output=True, env=env)
                self.assertEqual(
                    (result.returncode, result.stderr),
                    (1, b"HMI layout: Plugins/.NbtManager.setup is a symbolic link\n"),
                )
                self.assertFalse(self.root.exists())
                self.assertEqual(self.victim.read_text(), "unchanged")

    def test_bootstrap_retries_interrupted_hmi_registration(self):
        self.root = Path(self.tmp.name) / "bootstrap-managed"
        hmi = Path(self.tmp.name) / "hmi"
        hmi.mkdir(mode=0o700)
        release = (self.path / "release-1").read_bytes()
        key = (self.path / "manager.pub").read_bytes()
        args = [LAUNCHER, "--bootstrap-manager", str(len(key)), str(len(release)), "demo-1", hashlib.sha256(release).hexdigest()]
        env = dict(os.environ, NBT_TEST_MANAGER_ROOT=str(self.root), NBT_TEST_HMI_ROOT=str(hmi))
        self.assertEqual(subprocess.run(args, input=key + release, capture_output=True,
                                        env=dict(env, NBT_HMI_SETUP_FAULT="written-2")).returncode, 91)
        result = subprocess.run(args, input=key + release, capture_output=True, env=env)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout, b"INSTALLED\n")
        self.assertEqual(self.state()["slot"], "0")
        self.assertTrue((hmi / "Plugins/NbtManager/NbtManager.manifest").is_file())

    def test_bootstrap_refuses_unsafe_parent_or_existing_root(self):
        self.root = Path(self.tmp.name) / "bootstrap-managed"
        self.root.symlink_to(self.victim.parent, target_is_directory=True)
        release = (self.path / "release-1").read_bytes()
        key = (self.path / "manager.pub").read_bytes()
        args = [LAUNCHER, "--bootstrap-manager", str(len(key)), str(len(release)), "demo-1", hashlib.sha256(release).hexdigest()]
        hmi = Path(self.tmp.name) / "hmi"
        hmi.mkdir(mode=0o700)
        result = subprocess.run(args, input=key + release, capture_output=True,
                                env=dict(os.environ, NBT_TEST_MANAGER_ROOT=str(self.root), NBT_TEST_HMI_ROOT=str(hmi)))
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual(self.victim.read_text(), "unchanged")

    def test_first_setup_is_idempotent_and_keeps_unrelated_files(self):
        self.root = Path(self.tmp.name) / "new-managed"
        self.root.mkdir(mode=0o700)
        args = (SETUP, self.root, self.path / "release-1", self.path / "manager.pub", "demo-1")
        result = run(*args)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(run(*args).returncode, 0)
        self.assertEqual(self.state()["slot"], "0")
        self.assertEqual((self.root / "manager/nbt-manager-launcher").read_bytes(), (self.path / "launcher").read_bytes())
        self.assertEqual((self.root / "manager/slots/0/gui").read_bytes(), (self.path / "gui-1").read_bytes())
        self.assertEqual(self.victim.read_text(), "unchanged")

    def test_first_setup_retries_published_files_after_interruption(self):
        for fault in ("key", "profile", "launcher", "upload",
                      "key-created", "key-written", "key-synced", "profile-created",
                      "profile-written", "profile-synced", "launcher-created", "launcher-written",
                      "launcher-synced", "upload-created", "upload-written", "upload-synced"):
            with self.subTest(fault=fault), scratch.Folder() as directory:
                original = self.root
                self.root = Path(directory) / "managed"
                self.root.mkdir(mode=0o700)
                args = (SETUP, self.root, self.path / "release-1", self.path / "manager.pub", "demo-1")
                self.assertEqual(run(*args, env=dict(os.environ, NBT_MANAGER_SETUP_FAULT=fault)).returncode, 91)
                result = run(*args)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(self.state()["slot"], "0")
                self.root = original

    def test_first_setup_retries_each_interrupted_slot_write(self):
        for fault in ("release-created", "release-written", "release-synced", "release",
                      "gui-created", "gui-written", "gui-synced", "gui", "worker-created",
                      "worker-written", "worker-synced", "worker", "slot-synced"):
            with self.subTest(fault=fault), scratch.Folder() as directory:
                original = self.root
                self.root = Path(directory) / "managed"
                self.root.mkdir(mode=0o700)
                args = (SETUP, self.root, self.path / "release-1", self.path / "manager.pub", "demo-1")
                self.assertEqual(run(*args, env=dict(os.environ, NBT_MANAGER_STAGE_FAULT=fault)).returncode, 91)
                result = run(*args)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(self.state()["slot"], "0")
                self.assertEqual((self.root / "manager/slots/0/gui").read_bytes(), (self.path / "gui-1").read_bytes())
                self.root = original

    def test_first_setup_rejects_conflicting_initial_slot_without_replacement(self):
        self.root = Path(self.tmp.name) / "new-managed"
        self.root.mkdir(mode=0o700)
        args = (SETUP, self.root, self.path / "release-1", self.path / "manager.pub", "demo-1")
        self.assertEqual(run(*args, env=dict(os.environ, NBT_MANAGER_STAGE_FAULT="gui-created")).returncode, 91)
        gui = self.root / "manager/slots/0/gui"
        gui.write_bytes(b"conflict")
        self.assertNotEqual(run(*args).returncode, 0)
        self.assertEqual(gui.read_bytes(), b"conflict")
        self.assertEqual(self.victim.read_text(), "unchanged")

    def test_setup_preflight_rejects_conflicts_before_layout_changes(self):
        self.root = Path(self.tmp.name) / "new-managed"
        self.root.mkdir(mode=0o700)
        (self.root / "trust").mkdir(mode=0o700)
        key = self.root / "trust/manager.pem"
        key.write_text("conflicting key")
        key.chmod(0o600)
        args = (SETUP, self.root, self.path / "release-1", self.path / "manager.pub", "demo-1")
        self.assertNotEqual(run(*args).returncode, 0)
        self.assertEqual(key.read_text(), "conflicting key")
        self.assertEqual(sorted(path.name for path in self.root.iterdir()), ["trust"])

    def test_existing_manager_without_launcher_is_not_reported_as_installed(self):
        self.root = Path(self.tmp.name) / "new-managed"
        self.root.mkdir(mode=0o700)
        args = (SETUP, self.root, self.path / "release-1", self.path / "manager.pub", "demo-1")
        self.assertEqual(run(*args).returncode, 0)
        launcher = self.root / "manager/nbt-manager-launcher"
        launcher.unlink()
        self.assertNotEqual(run(*args).returncode, 0)
        self.assertFalse(launcher.exists())
        self.assertEqual(self.state()["slot"], "0")
        self.assertEqual(self.victim.read_text(), "unchanged")

    def test_corrupt_existing_manager_record_is_checked_before_layout_changes(self):
        self.root = Path(self.tmp.name) / "new-managed"
        (self.root / "state/manager").mkdir(parents=True, mode=0o700)
        for path in (self.root, self.root / "state", self.root / "state/manager"):
            path.chmod(0o700)
        record = self.root / "state/manager/activation"
        record.write_text("corrupt")
        record.chmod(0o600)
        args = (SETUP, self.root, self.path / "release-1", self.path / "manager.pub", "demo-1")
        self.assertNotEqual(run(*args).returncode, 0)
        self.assertEqual(sorted(path.name for path in self.root.iterdir()), ["state"])
        self.assertEqual(record.read_text(), "corrupt")

    def test_first_setup_rejects_bad_key_and_conflicting_files(self):
        self.root = Path(self.tmp.name) / "new-managed"
        self.root.mkdir(mode=0o700)
        args = (SETUP, self.root, self.path / "release-1", self.path / "other.pub", "demo-1")
        self.assertNotEqual(run(*args).returncode, 0)
        self.assertEqual(list(self.root.iterdir()), [])
        (self.root / "trust").mkdir(mode=0o700)
        (self.root / "trust/manager.pem").symlink_to(self.victim)
        args = (SETUP, self.root, self.path / "release-1", self.path / "manager.pub", "demo-1")
        self.assertNotEqual(run(*args).returncode, 0)
        self.assertEqual(self.victim.read_text(), "unchanged")
        self.assertFalse((self.root / "manager/nbt-manager-launcher").exists())

    def test_signed_initial_update_and_rollback(self):
        self.baseline()
        slot0 = self.root / "manager/slots/0"
        self.assertEqual((slot0 / "gui").read_bytes(), (self.path / "gui-1").read_bytes())
        self.upload(2)
        result = self.stage("update")
        self.assertEqual(result.returncode, 0, result.stderr)
        slot1 = self.root / "manager/slots/1"
        self.assertEqual((slot1 / "worker").read_bytes(), (self.path / "worker-2").read_bytes())
        self.assertEqual((self.state()["phase"], self.state()["slot"]), ("pending", "1"))
        self.assertEqual(run(STORE, self.root, "rollback", 1).returncode, 0)
        self.assertEqual(self.state()["slot"], "0")
        self.assertEqual((slot0 / "gui").read_bytes(), (self.path / "gui-1").read_bytes())
        self.assertEqual(self.stage("update").returncode, 0)

    def test_stage_interruption_keeps_known_good(self):
        for fault in ("release", "gui", "worker", "slot-synced", "record"):
            with self.subTest(fault=fault), scratch.Folder() as directory:
                old = self.tmp, self.root, self.victim
                self.tmp = scratch.Folder(dir=directory)
                self.root = Path(self.tmp.name) / "managed"
                for path in ("data", "state/manager", "trust/apps", "manager/slots/0", "manager/slots/1"):
                    (self.root / path).mkdir(parents=True, mode=0o700)
                for path in [self.root, *self.root.rglob("*")]:
                    if path.is_dir(): path.chmod(0o700)
                shutil.copyfile(self.path / "manager.pub", self.root / "trust/manager.pem")
                (self.root / "trust/manager.conf").write_text("NBTMANAGERPROFILE1\ncompat=demo-1\n")
                (self.root / "trust/manager.pem").chmod(0o600)
                (self.root / "trust/manager.conf").chmod(0o600)
                self.baseline()
                self.upload(2)
                self.assertEqual(self.stage("update", fault).returncode, 91)
                state = self.state()
                if state["phase"] == "pending":
                    self.assertEqual(run(STORE, self.root, "rollback", 1).returncode, 0)
                self.assertEqual((self.root / "manager/slots/0/gui").read_bytes(), (self.path / "gui-1").read_bytes())
                self.assertEqual(self.stage("update").returncode, 0)
                self.tmp.cleanup()
                self.tmp, self.root, self.victim = old

    def test_rejects_untrusted_release_and_symlink_in_inactive_slot(self):
        self.baseline()
        self.upload(3)
        self.assertNotEqual(self.stage("update").returncode, 0)
        self.upload(2)
        (self.root / "manager/slots/1/gui").symlink_to(self.victim)
        self.assertNotEqual(self.stage("update").returncode, 0)
        self.assertEqual(self.victim.read_text(), "unchanged")
        self.assertEqual(self.state()["slot"], "0")

    def test_corrupt_known_good_does_not_clear_inactive_slot(self):
        self.baseline()
        (self.root / "manager/slots/0/gui").write_bytes(b"corrupt")
        sentinel = self.root / "manager/slots/1/gui"
        sentinel.write_bytes(b"preserve")
        self.upload(2)
        self.assertNotEqual(self.stage("update").returncode, 0)
        self.assertEqual(sentinel.read_bytes(), b"preserve")
        self.assertEqual(self.state()["slot"], "0")

    def test_replay_and_bad_profile_are_rejected(self):
        self.baseline()
        self.assertNotEqual(self.stage("update").returncode, 0)
        self.upload(2)
        (self.root / "trust/manager.conf").write_text("NBTMANAGERPROFILE1\ncompat=wrong\n")
        self.assertNotEqual(self.stage("update").returncode, 0)
        self.assertEqual(self.state()["phase"], "stable")

    def test_running_manager_blocks_staging(self):
        self.baseline()
        self.upload(2)
        with (self.root / "manager/gui.lock").open("r+") as lock:
            fcntl.lockf(lock.fileno(), fcntl.LOCK_EX | fcntl.LOCK_NB)
            self.assertNotEqual(self.stage("update").returncode, 0)
        self.assertEqual(self.state()["slot"], "0")
        self.assertFalse((self.root / "manager/slots/1/gui").exists())

    def test_trust_key_symlink_is_rejected(self):
        self.baseline()
        self.upload(2)
        key = self.root / "trust/manager.pem"
        key.unlink()
        key.symlink_to(self.victim)
        self.assertNotEqual(self.stage("update").returncode, 0)
        self.assertEqual(self.victim.read_text(), "unchanged")
        self.assertEqual(self.state()["slot"], "0")

    def test_hard_link_in_inactive_slot_is_rejected(self):
        self.baseline()
        self.upload(2)
        os.link(self.victim, self.root / "manager/slots/1/gui")
        self.assertNotEqual(self.stage("update").returncode, 0)
        self.assertEqual(self.victim.read_text(), "unchanged")
        self.assertEqual(self.state()["slot"], "0")

    def test_failed_write_and_flush_preserve_current_slot(self):
        self.baseline()
        self.upload(2)
        for error in ("release-write", "gui-sync", "worker-sync", "slot-sync"):
            with self.subTest(error=error):
                self.assertNotEqual(self.stage("update", error=error).returncode, 0)
                self.assertEqual(self.state()["phase"], "stable")
                self.assertEqual((self.root / "manager/slots/0/gui").read_bytes(), (self.path / "gui-1").read_bytes())
                self.assertEqual(self.stage("update").returncode, 0)
                self.assertEqual(run(STORE, self.root, "rollback", 1).returncode, 0)

    def approved(self, sequence):
        """What the worker leaves once the driver approved a release from a phone."""
        self.upload(sequence)
        digest = hashlib.sha256((self.path / f"release-{sequence}").read_bytes()).hexdigest()
        request = self.root / "state/manager/stage.request"
        request.write_text(f"NBTSTAGE1\nsha256={digest}\n")
        request.chmod(0o600)

    def test_an_approved_release_is_moved_into_its_slot(self):
        self.baseline()
        self.approved(2)
        upload = self.root / "state/manager/release.upload"
        inode = upload.stat().st_ino
        result = self.stage("requested")
        self.assertEqual((result.returncode, result.stdout), (0, b"1\n"), result.stderr)
        release = self.root / "manager/slots/1/release.nbtr"
        self.assertEqual(release.stat().st_ino, inode)  # the file itself: no second copy written
        self.assertEqual(release.read_bytes(), (self.path / "release-2").read_bytes())
        self.assertFalse(upload.exists())
        self.assertEqual((self.root / "manager/slots/1/gui").read_bytes(), (self.path / "gui-2").read_bytes())
        self.assertEqual((self.state()["phase"], self.state()["slot"]), ("pending", "1"))

    def test_an_approved_release_changed_before_staging_is_refused(self):
        self.baseline()
        self.approved(2)
        upload = self.root / "state/manager/release.upload"
        data = upload.read_bytes()
        upload.write_bytes(data[:-1] + bytes([data[-1] ^ 1]))
        self.assertEqual(self.stage("requested").returncode, 1)
        self.assertFalse((self.root / "manager/slots/1/release.nbtr").exists())
        self.assertEqual((self.state()["phase"], int(self.state()["sequence"])), ("stable", 1))

    def test_a_power_cut_while_an_approved_release_is_staged(self):
        """At any step the running version stays whole and starts; sent again, the update takes."""
        steps = ("release-moved", "release", "gui-created", "gui-written", "gui-synced", "gui",
                 "worker-created", "worker-written", "worker-synced", "worker", "slot-synced", "record")
        for step in steps:
            with self.subTest(step=step), scratch.Folder() as directory:
                original = self.root
                shutil.copytree(original, Path(directory) / "managed", symlinks=True)
                self.root = Path(directory) / "managed"
                try:
                    self.baseline()
                    self.approved(2)
                    self.assertEqual(self.stage("requested", fault=step).returncode, 91)
                    for name in ("gui", "worker"):
                        self.assertEqual((self.root / "manager/slots/0" / name).read_bytes(),
                                         (self.path / f"{name}-1").read_bytes())
                    # The request was used up: the next opening starts what the record says.
                    again = self.stage("requested")
                    self.assertEqual((again.returncode, again.stdout), (0, b"0\n"))
                    state = self.state()
                    if step == "record":
                        self.assertEqual((state["phase"], int(state["sequence"])), ("pending", 2))
                        continue
                    self.assertEqual((state["phase"], int(state["sequence"])), ("stable", 1))
                    self.approved(2)
                    result = self.stage("requested")
                    self.assertEqual((result.returncode, result.stdout), (0, b"1\n"), result.stderr)
                    self.assertEqual(self.state()["phase"], "pending")
                finally:
                    self.root = original

    def test_a_full_or_failing_disk_keeps_the_running_version(self):
        self.baseline()
        for error in ("gui-sync", "worker-sync", "slot-sync"):
            with self.subTest(error=error):
                self.approved(2)
                self.assertEqual(self.stage("requested", error=error).returncode, 1)
                self.assertEqual((self.state()["phase"], int(self.state()["sequence"])), ("stable", 1))
        self.approved(2)
        self.assertEqual(self.stage("requested").returncode, 0)

    def test_the_running_version_is_checked_once_for_an_approved_update(self):
        # Damaged between the two steps, so that a second check would refuse it.
        for action, expected in (("select", "1 1 2"), ("select-all", "0 0 2")):
            with self.subTest(action=action), scratch.Folder() as directory:
                original = self.root
                shutil.copytree(original, Path(directory) / "managed", symlinks=True)
                self.root = Path(directory) / "managed"
                try:
                    self.baseline()
                    self.approved(2)
                    result = self.stage(action)
                    self.assertEqual((result.returncode, result.stdout.decode().strip()), (0, expected), result.stderr)
                finally:
                    self.root = original

    def test_a_damaged_running_version_is_still_found_before_staging(self):
        self.baseline()
        self.approved(2)
        (self.root / "manager/slots/0/gui").write_bytes(b"damaged")
        self.assertEqual(self.stage("requested").returncode, 1)
        self.assertEqual(int(self.state()["sequence"]), 1)

    def worker(self, healthy):
        # Unhealthy: gone after HELLO. One that answers, `ERR list` too, is alive
        # (tests/test_bad_state.py, test_manager_gui.py).
        path = Path(self.tmp.name) / ("worker-good" if healthy else "worker-bad")
        reply = "APPS\\t0\\n"
        path.write_text('''#!/usr/bin/python3
import os, sys
fd, root = int(sys.argv[2]), sys.argv[4]
def line():
    data = b""
    while not data.endswith(b"\\n"):
        chunk = os.read(fd, 1)
        if not chunk: return b""
        data += chunk
    return data
if line() != b"HELLO 1\\n": sys.exit(1)
os.write(fd, b"HELLO\\t1\\n")
if not ''' + repr(healthy) + ''': sys.exit(1)
open(root + "/worker-started", "w").close()
while True:
    request = line()
    if not request: break
    if request.startswith(b"PHONE STATUS"):
        os.write(fd, b"PHONE\\tnone\\n")
    elif request.startswith(b"SETUP"):
        os.write(fd, b"SETUP\\tcurrent\\n")
    elif request.startswith(b"STATUS"):
        os.write(fd, b"STATUS\\t0\\t-\\t-\\t-\\t0\\t-\\tIdle\\n")
    else:
        os.write(fd, b"RUNNING\\t0\\n" if request.startswith(b"RUNNING") else b"''' + reply + '''")
open(root + "/worker-stopped", "w").close()
''')
        path.chmod(0o700)
        return path

    def launch(self, worker, gui=GUI):
        from test_layer_manager import fake_layer_manager
        env = dict(os.environ, NBT_TEST_MANAGER_ROOT=str(self.root),
                   NBT_TEST_MANAGER_GUI=str(gui), NBT_TEST_MANAGER_WORKER=str(worker),
                   **fake_layer_manager(self.tmp.name, bound_after=1))
        return subprocess.Popen([LAUNCHER, "--open"], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

    def wait_for(self, predicate, timeout=10):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if predicate(): return
            time.sleep(0.1)
        self.fail("timed out waiting for supervisor")

    def door(self, ready=True, **extra):
        worker = Path(self.tmp.name) / "door-worker"
        worker.write_text('''#!/usr/bin/python3
import os, sys, time
assert sys.argv[1:4] == ["--door", "--ready-fd", "3"]
root = sys.argv[5]
with open(root + "/door-pid", "w") as output:
    output.write(str(os.getpid()))
if ''' + repr(ready) + ''':
    os.write(3, b"READY\\n")
os.close(3)
for fd in (0, 1, 2):
    os.close(fd)
time.sleep(30)
''')
        worker.chmod(0o700)
        env = dict(os.environ, NBT_TEST_MANAGER_ROOT=str(self.root),
                   NBT_TEST_MANAGER_WORKER=str(worker), **extra)
        result = run(LAUNCHER, "--door", env=env)
        pid_file = self.root / "door-pid"
        if pid_file.exists():
            pid = int(pid_file.read_text())
            def stop():
                try: os.kill(pid, signal.SIGTERM)
                except ProcessLookupError: pass
            self.addCleanup(stop)
        return result

    def test_door_verifies_previous_slot_during_pending_activation(self):
        self.baseline()
        self.upload(2)
        self.assertEqual(self.stage("update").returncode, 0)
        # An unproven active worker is never selected for the boot listener.
        (self.root / "manager/slots/1/worker").write_bytes(b"corrupt trial")
        self.assertEqual(self.door().returncode, 0)
        with (self.root / "state/manager/operation.lock").open("r+") as lock:
            fcntl.lockf(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        (self.root / "manager/slots/0/worker").write_bytes(b"corrupt known-good")
        (self.root / "door-pid").unlink()
        self.assertNotEqual(self.door().returncode, 0)
        self.assertFalse((self.root / "door-pid").exists())
        self.assertEqual(self.state()["phase"], "pending")

    def test_door_gives_its_start_back_while_the_manager_is_open(self):
        # Manager 0.18.6 in the car: opened right after boot, its session held
        # the operation lock; the plugin's three door starts all failed on it
        # and phones had no door until the next boot.
        self.baseline()
        starts = Path(self.tmp.name) / "door-starts"
        starts.write_text("3")
        starts.chmod(0o600)
        with (self.root / "state/manager/operation.lock").open("r+") as lock:
            fcntl.lockf(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
            self.assertNotEqual(self.door(NBT_TEST_DOOR_STARTS=str(starts)).returncode, 0)
            self.assertFalse((self.root / "door-pid").exists())
            self.assertEqual(starts.read_text(), "2")
        # A real failure (no ready worker) keeps its claim.
        self.assertNotEqual(self.door(ready=False, NBT_TEST_DOOR_STARTS=str(starts)).returncode, 0)
        self.assertEqual(starts.read_text(), "2")
        self.assertEqual(self.door(NBT_TEST_DOOR_STARTS=str(starts)).returncode, 0)

    def test_door_requires_worker_readiness_before_releasing_operation_lock(self):
        self.baseline()
        self.assertNotEqual(self.door(ready=False).returncode, 0)
        with (self.root / "state/manager/operation.lock").open("r+") as lock:
            fcntl.lockf(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)

    def autostart(self, exit_code=0):
        worker = Path(self.tmp.name) / "autostart-worker"
        worker.write_text('''#!/usr/bin/python3
import fcntl, sys
assert sys.argv[1:3] == ["--autostart", "--root"], sys.argv
root = sys.argv[3]
try:
    with open(root + "/state/manager/operation.lock", "r+") as lock:
        fcntl.lockf(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
    held = "free"
except OSError:
    held = "held"
with open(root + "/autostart-ran", "w") as output:
    output.write(held)
sys.exit(''' + str(exit_code) + ''')
''')
        worker.chmod(0o700)
        env = dict(os.environ, NBT_TEST_MANAGER_ROOT=str(self.root),
                   NBT_TEST_MANAGER_WORKER=str(worker))
        return run(LAUNCHER, "--autostart", env=env)

    def test_autostart_dispatches_with_the_known_good_worker_under_the_operation_lock(self):
        self.baseline()
        self.assertEqual(self.autostart().returncode, 0)
        # The dispatch ran while the launcher held the operation lock, and released it after.
        self.assertEqual((self.root / "autostart-ran").read_text(), "held")
        with (self.root / "state/manager/operation.lock").open("r+") as lock:
            fcntl.lockf(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        self.assertNotEqual(self.autostart(exit_code=1).returncode, 0)
        # During a pending activation only the previous, known-good slot is used.
        self.upload(2)
        self.assertEqual(self.stage("update").returncode, 0)
        (self.root / "manager/slots/1/worker").write_bytes(b"corrupt trial")
        (self.root / "autostart-ran").unlink()
        self.assertEqual(self.autostart().returncode, 0)
        (self.root / "manager/slots/0/worker").write_bytes(b"corrupt known-good")
        (self.root / "autostart-ran").unlink()
        self.assertNotEqual(self.autostart().returncode, 0)
        self.assertFalse((self.root / "autostart-ran").exists())
        self.assertEqual(self.state()["phase"], "pending")

    def test_a_refused_operation_lock_is_not_an_open_manager(self):
        # Taken for one, the automatic starts were handed to a manager that did not run: lost.
        self.baseline()
        (self.root / "state/manager/operation.lock").chmod(0o666)  # never opened
        handover = Path(self.tmp.name) / "handover"
        handover.write_text("0")
        handover.chmod(0o600)
        debug = self.root / "manager/debug.log"
        debug.touch(mode=0o600)
        with mock.patch.dict(os.environ, {"NBT_TEST_AUTOSTART_HANDOVER": str(handover)}):
            self.assertNotEqual(self.autostart().returncode, 0)
        self.assertEqual(handover.read_text(), "0")
        self.assertFalse((self.root / "autostart-ran").exists())
        log = debug.read_text()
        self.assertIn("the lock of manager cannot be taken (errno 1)", log)
        self.assertNotIn("the manager is open", log)
        # Nor is an update told that another operation runs.
        self.upload(2)
        result = self.stage("update")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn(b"the manager's disk refuses its lock", result.stderr + result.stdout)

    def test_open_waits_for_the_boots_automatic_starts(self):
        # A press on the entry while they held the lock was lost: iDrive's holding page for 10 s.
        self.baseline()
        worker = Path(self.tmp.name) / "worker-open"
        worker.write_text('''#!/usr/bin/python3
import sys
open(sys.argv[4] + "/worker-started", "w").close()
sys.exit(1)
''')
        worker.chmod(0o700)
        with (self.root / "state/manager/operation.lock").open("r+") as lock:
            fcntl.lockf(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
            process = self.launch(worker)
            time.sleep(0.6)
            self.assertIsNone(process.poll())
            self.assertFalse((self.root / "worker-started").exists())
            fcntl.lockf(lock, fcntl.LOCK_UN)
        try:
            self.wait_for(lambda: (self.root / "worker-started").exists())
        finally:
            process.terminate()
            process.wait()

    def test_launcher_owns_the_worker_and_restarts_both_after_its_death(self):
        self.baseline()
        worker = Path(self.tmp.name) / "worker-dies-once"
        worker.write_text('''#!/usr/bin/python3
import os, sys
fd, root = int(sys.argv[2]), sys.argv[4]
with open(root + "/worker-parents", "a") as output:
    output.write(str(os.getppid()) + "\\n")
def line():
    data = b""
    while not data.endswith(b"\\n"):
        chunk = os.read(fd, 1)
        if not chunk: return b""
        data += chunk
    return data
if line() != b"HELLO 1\\n": sys.exit(1)
os.write(fd, b"HELLO\\t1\\n")
if not os.path.exists(root + "/worker-died"):
    open(root + "/worker-died", "w").close()
    sys.exit(3)
open(root + "/worker-started", "w").close()
while line():
    os.write(fd, b"APPS\\t0\\n")
open(root + "/worker-stopped", "w").close()
''')
        worker.chmod(0o700)
        process = self.launch(worker)
        try:
            self.wait_for(lambda: (self.root / "worker-started").exists())
            parents = (self.root / "worker-parents").read_text().split()
            self.assertEqual(parents, [str(process.pid)] * 2)
            self.assertIsNone(process.poll())
            # The manager's own crash report (PROTOCOL.md, "Crash reports").
            header, _, body = (self.root / "state/manager/crash.0").read_text().partition("\n\n")
            fields = header.splitlines()
            self.assertEqual(fields[:5], ["NBT Manager crash report", "Application: manager",
                                          "Version: 0.0.1", "Sequence: 1", "Report: 1"])
            # The GUI saw its worker go first and closed (PROTOCOL.md, status 1).
            self.assertEqual(fields[-2], "Ended: manager GUI exited with status 1")
            self.assertRegex(fields[-1], r"^Car ID: [0-9a-f]{32}$")
            # ... and named the step that failed (crash-intake #32)
            self.assertRegex(body, r"\[manager\] stage: closing\.done \((start\.worker|LIST\.ended)\)\n")
        finally:
            process.send_signal(signal.SIGTERM)
            process.wait(timeout=10)
        self.wait_for(lambda: (self.root / "worker-stopped").exists())

    def test_launcher_restores_idrive_after_a_gui_crash(self):
        from fake_hold import FakeHold
        from test_layer_manager import fake_layer_manager
        self.baseline()
        lm = fake_layer_manager(self.tmp.name, bound_after=1)
        state = Path(lm["NBT_FAKE_LM_STATE"])
        calls = Path(lm["NBT_FAKE_LM_LOG"])
        hold = FakeHold(self.tmp.name).start()
        self.addCleanup(hold.stop)
        env = dict(os.environ, NBT_TEST_MANAGER_ROOT=str(self.root), NBT_TEST_MANAGER_GUI=str(GUI),
                   NBT_TEST_MANAGER_WORKER=str(self.worker(True)), **lm, **hold.env)
        process = subprocess.Popen([LAUNCHER, "--open"], env=env, stdout=subprocess.DEVNULL,
                                   stderr=subprocess.DEVNULL)
        try:
            self.wait_for(lambda: json.loads(state.read_text())["order"] == [1290])
            gui = next(int(line.split()[0]) for line in calls.read_text().splitlines()
                       if line.endswith("render order 0x50a"))
            self.assertNotEqual(gui, process.pid)
            os.kill(gui, signal.SIGKILL)
            # The launcher, not the dead GUI, gives iDrive the panel back.
            self.wait_for(lambda: "%d set layer 0x80000000 render order 0x100" % process.pid
                          in calls.read_text())
        finally:
            process.send_signal(signal.SIGTERM)
            process.wait(timeout=15)

    def worker_that_goes(self, times):
        """A worker that ends `times` times, each once the test says so (the file "go")."""
        worker = Path(self.tmp.name) / "worker-goes"
        worker.write_text('''#!/usr/bin/python3
import os, select, sys
fd, root = int(sys.argv[2]), sys.argv[4]
while True:
    data = b""
    while not data.endswith(b"\\n"):
        if os.path.exists(root + "/go"):
            left = int(open(root + "/go").read())
            if left:
                open(root + "/go", "w").write(str(left - 1))
                sys.exit(3)
        if not select.select([fd], [], [], 0.05)[0]:
            continue
        byte = os.read(fd, 1)
        if not byte:
            sys.exit(0)
        data += byte
    os.write(fd, b"HELLO\\t1\\n" if data == b"HELLO 1\\n" else
             b"APPS\\t0\\n" if data == b"LIST\\n" else b"RUNNING\\t-\\n")
''')
        worker.chmod(0o700)
        return worker

    def worker_that_hangs(self, after, seconds=600, once=False):
        """A worker that answers for `after` seconds from its first LIST, then says nothing for
        `seconds`; `once`: the first one only."""
        worker = Path(self.tmp.name) / "worker-hangs"
        worker.write_text('''#!/usr/bin/python3
import os, sys, time
fd, root = int(sys.argv[2]), sys.argv[4]
hangs = not (%r and os.path.exists(root + "/hung"))
since = None
while True:
    data = b""
    while not data.endswith(b"\\n"):
        byte = os.read(fd, 1)
        if not byte:
            sys.exit(0)
        data += byte
    if data == b"LIST\\n" and since is None:
        since = time.monotonic()
    if hangs and since is not None and time.monotonic() - since >= %r:
        hangs = False
        open(root + "/hung", "w").close()
        time.sleep(%r)
    os.write(fd, b"HELLO\\t1\\n" if data == b"HELLO 1\\n" else
             b"APPS\\t0\\n" if data == b"LIST\\n" else
             b"SETUP\\tcurrent\\n" if data.startswith(b"SETUP") else
             b"PHONE\\tnone\\n" if data.startswith(b"PHONE STATUS") else
             b"STATUS\\t0\\t-\\t-\\t-\\t0\\t-\\tIdle\\n" if data.startswith(b"STATUS") else b"RUNNING\\t-\\n")
''' % (once, after, seconds))
        worker.chmod(0o700)
        return worker

    def shown_menu(self, worker):
        """The real menu under the launcher, shown over an iDrive that holds the entry's state."""
        from fake_hold import FakeHold
        from test_layer_manager import fake_layer_manager
        self.baseline()
        debug = self.root / "manager/debug.log"
        debug.write_text("")
        debug.chmod(0o600)
        lm = fake_layer_manager(self.tmp.name, bound_after=1)
        hold = FakeHold(self.tmp.name).start()
        self.addCleanup(hold.stop)
        env = dict(os.environ, NBT_TEST_MANAGER_ROOT=str(self.root), NBT_TEST_MANAGER_GUI=str(GUI),
                   NBT_TEST_MANAGER_WORKER=str(worker), **lm, **hold.env)
        process = subprocess.Popen([LAUNCHER, "--open"], env=env, stdout=subprocess.DEVNULL,
                                   stderr=subprocess.DEVNULL)
        self.addCleanup(process.wait, 15)
        self.addCleanup(process.terminate)
        state = Path(lm["NBT_FAKE_LM_STATE"])
        self.wait_for(lambda: json.loads(state.read_text())["order"] == [1290])
        self.wait_for(lambda: "GUI ready" in debug.read_text())
        hold.stop()  # iDrive held already: the plugin says nothing more
        return process, debug, state, hold

    def test_a_menu_that_lost_its_worker_comes_back_by_itself(self):
        # Simulator, 30 Dec 2026: the menu started again hidden, iDrive let go, and stayed so
        # for the two minutes of idling.
        process, debug, state, hold = self.shown_menu(self.worker_that_goes(1))
        gone = []  # the plugin's own look, each 100 ms: the line fresh, its writer running
        ended = threading.Event()

        def watch():
            while not ended.wait(0.1):
                try:
                    pid, beat = map(int, hold.liveness.read_text().split())
                    os.kill(pid, 0)
                    if time.monotonic() * 1000 - beat > 3000:
                        gone.append("stale")
                except (OSError, ValueError) as error:
                    gone.append(repr(error))
        watcher = threading.Thread(target=watch)
        watcher.start()
        try:
            (self.root / "go").write_text("1")
            try:
                self.wait_for(lambda: "started after a lost worker; shown at once" in debug.read_text())
            except AssertionError:
                self.fail(debug.read_text()[-4000:])
            self.wait_for(lambda: json.loads(state.read_text())["order"] == [1290])
        finally:
            ended.set()
            watcher.join()
        self.assertLessEqual(len(gone), 1, gone)  # a line being written may be read empty
        log = debug.read_text()
        self.assertIn("worker channel lost", log)
        self.assertNotIn("iDrive released", log)
        self.assertIsNone(process.poll())
        # Reported as before.
        self.assertIn("Ended: manager GUI exited with status 1",
                      (self.root / "state/manager/crash.0").read_text())

    def test_a_menu_that_keeps_losing_its_worker_lets_idrive_go(self):
        process, debug, state, hold = self.shown_menu(self.worker_that_goes(9))
        (self.root / "go").write_text("9")
        self.assertNotEqual(process.wait(timeout=25), 0)
        self.assertFalse(hold.liveness.exists(), "the plugin would keep iDrive held")
        self.assertNotEqual(json.loads(state.read_text())["order"], [1290])

    def test_candidate_worker_failure_rolls_back(self):
        self.baseline()
        self.upload(2)
        self.assertEqual(self.stage("update").returncode, 0)
        process = self.launch(self.worker(False))
        self.assertNotEqual(process.wait(timeout=12), 0)
        state = self.state()
        self.assertEqual((state["phase"], state["slot"], int(state["sequence"])), ("stable", "0", 1))

    def test_candidate_whose_worker_hangs_is_not_confirmed(self):
        # 0.59.2 to 0.60.5: confirmed after 5 s, before the menu gave its worker up (5 s for an
        # answer), so the release before it was gone and the manager could not be opened again.
        self.baseline()
        self.upload(2)
        self.assertEqual(self.stage("update").returncode, 0)
        debug = self.root / "manager/debug.log"
        debug.write_text("")
        debug.chmod(0o600)
        process = self.launch(self.worker_that_hangs(1.0))
        try:
            self.wait_for(lambda: "GUI ready" in debug.read_text())
            self.wait_for(lambda: "restart in" in debug.read_text(), timeout=40)
            self.assertEqual(self.state()["phase"], "trial")
        finally:
            process.kill()
            process.wait(timeout=10)
        # The next opening goes back to the release before.
        (self.root / "worker-started").unlink(missing_ok=True)
        after = self.launch(self.worker(True))
        try:
            self.wait_for(lambda: (self.root / "worker-started").exists())
            state = self.state()
            self.assertEqual((state["phase"], state["slot"], int(state["sequence"])), ("stable", "0", 1))
        finally:
            after.send_signal(signal.SIGTERM)
            after.wait(timeout=15)

    def test_candidate_whose_worker_hangs_late_in_the_check_is_not_confirmed(self):
        # Halfway through the 5 s: the menu itself beats on well past them.
        self.baseline()
        self.upload(2)
        self.assertEqual(self.stage("update").returncode, 0)
        debug = self.root / "manager/debug.log"
        debug.write_text("")
        debug.chmod(0o600)
        process = self.launch(self.worker_that_hangs(2.5))
        try:
            self.wait_for(lambda: "GUI ready" in debug.read_text())
            time.sleep(7)
            self.assertIsNone(process.poll())
            self.assertEqual(self.state()["phase"], "trial")
        finally:
            process.kill()
            process.wait(timeout=10)

    def test_candidate_whose_worker_is_slow_once_is_confirmed(self):
        self.baseline()
        self.upload(2)
        self.assertEqual(self.stage("update").returncode, 0)
        process = self.launch(self.worker_that_hangs(3.0, 3.5))
        try:
            self.wait_for(lambda: self.state()["phase"] == "stable", timeout=20)
            state = self.state()
            self.assertEqual((state["slot"], int(state["sequence"])), ("1", 2))
        finally:
            process.send_signal(signal.SIGTERM)
            process.wait(timeout=15)

    def test_a_menu_whose_worker_hangs_is_back_soon_after_giving_it_up(self):
        # 0.60.4 and 0.60.5: iDrive held for 6 s without a menu, the hung worker waited for.
        process, debug, state, hold = self.shown_menu(self.worker_that_hangs(2.0, once=True))
        self.wait_for(lambda: "worker channel lost" in debug.read_text(), timeout=20)
        lost = time.monotonic()
        self.wait_for(lambda: "started after a lost worker; shown at once" in debug.read_text())
        self.assertLess(time.monotonic() - lost, 4)
        self.assertNotIn("iDrive released", debug.read_text())
        self.assertIsNone(process.poll())

    def test_restart_limit_and_reset_survive_launcher_restarts(self):
        self.baseline()
        for index in range(3):
            result = run(STORE, self.root, "restart", 1, 1000 + index)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(int(self.state()["restarts"]), index + 1)
        self.assertEqual(run(STORE, self.root, "restart", 1, 1003).returncode, 1)
        self.assertEqual(int(self.state()["restarts"]), 3)
        self.assertEqual(run(STORE, self.root, "clear-restarts", 1).returncode, 0)
        self.assertEqual(int(self.state()["restarts"]), 0)
        self.assertEqual(run(STORE, self.root, "restart", 1, 1004).returncode, 0)
        self.assertEqual(int(self.state()["restarts"]), 1)

    def test_a_menu_that_ran_a_minute_clears_the_count_of_its_crashes(self):
        # Two crashes, a good minute, later two more: it still comes back by itself. Without the
        # minute's reset the fourth of a long drive was the last (three restarts at most).
        self.baseline()
        gui = Path(self.tmp.name) / "gui-crashes"
        gui.write_text('''#!/usr/bin/python3
import fcntl, os, sys, time
root = sys.argv[sys.argv.index("--test-root") + 1]
with open(root + "/gui-starts", "a") as output:
    output.write("start\\n")
run = len(open(root + "/gui-starts").readlines())
fcntl.lockf(4, fcntl.LOCK_SH | fcntl.LOCK_NB)
while True:
    os.write(3, b"R")
    time.sleep(0.2)
    if run < 3 or os.path.exists(root + "/crash-%d" % run):
        sys.exit(1)
''')
        gui.chmod(0o700)
        starts = lambda: (self.root / "gui-starts").read_text().count("start")
        process = self.launch(self.worker(True), gui)
        try:
            self.wait_for(lambda: (self.root / "gui-starts").exists() and starts() == 3, timeout=20)
            began = time.monotonic()
            self.assertEqual(int(self.state()["restarts"]), 2)
            self.wait_for(lambda: int(self.state()["restarts"]) == 0, timeout=75)
            self.assertGreater(time.monotonic() - began, 55)
            for run_ in (3, 4):
                (self.root / f"crash-{run_}").touch()
                self.wait_for(lambda: starts() == run_ + 1, timeout=20)
            self.assertIsNone(process.poll())
        finally:
            process.send_signal(signal.SIGTERM)
            process.wait(timeout=10)

    def assert_gui_closes_without_restart(self, beats=5):
        gui = Path(self.tmp.name) / "gui-closes"
        gui.write_text('''#!/usr/bin/python3
import fcntl, os, sys, time
root = sys.argv[sys.argv.index("--test-root") + 1]
with open(root + "/gui-starts", "a") as output:
    output.write("start\\n")
fcntl.lockf(4, fcntl.LOCK_SH | fcntl.LOCK_NB)
for _ in range(%d):
    os.write(3, b"R")
    time.sleep(0.2)
os.close(3)
os.close(4)
time.sleep(0.3)
''' % beats)
        gui.chmod(0o700)
        process = self.launch(self.worker(True), gui)
        try:
            self.assertEqual(process.wait(timeout=15), 0)
        finally:
            if process.poll() is None:
                process.kill()
                process.wait(timeout=10)
        self.assertFalse((self.root / "state/manager/crash.0").exists())
        self.assertEqual((self.root / "gui-starts").read_text(), "start\n")

    def test_gui_closing_its_pipe_just_before_exit_is_a_close(self):
        # A GUI the user closes drops its heartbeat pipe and lease a moment
        # before it can be reaped; dev32 took that for a crash and restarted.
        self.baseline()
        self.assert_gui_closes_without_restart()

    def worker_and_gui(self, worker_status, gui_closes):
        """A worker that ends with `worker_status` once its channel closes (or, with a GUI that
        never closes it, by itself after a second, the first time), and a GUI that beats."""
        worker = Path(self.tmp.name) / "worker-ends"
        worker.write_text('''#!/usr/bin/python3
import os, select, sys
fd, root = int(sys.argv[2]), sys.argv[4]
first = not os.path.exists(root + "/worker-ran")
open(root + "/worker-ran", "w").close()
closes = %r
while closes or first:
    if not select.select([fd], [], [], None if closes else 1.0)[0] or not os.read(fd, 64):
        sys.exit(%d)
while os.read(fd, 64):
    pass
''' % (gui_closes, worker_status))
        gui = Path(self.tmp.name) / "gui-beats"
        gui.write_text('''#!/usr/bin/python3
import fcntl, os, sys, time
root = sys.argv[sys.argv.index("--test-root") + 1]
worker = int(sys.argv[sys.argv.index("--worker-fd") + 1])
with open(root + "/gui-starts", "a") as output:
    output.write("start\\n")
fcntl.lockf(4, fcntl.LOCK_SH | fcntl.LOCK_NB)
beats = 0
while %r or beats < 5:
    os.write(3, b"R")
    time.sleep(0.2)
    beats += 1
os.close(worker)  # closing: the worker ends at once, this GUI a second later
for _ in range(5):
    os.write(3, b"R")
    time.sleep(0.2)
''' % (not gui_closes))
        for script in (worker, gui):
            script.chmod(0o700)
        return worker, gui

    def test_worker_ending_before_the_gui_at_a_close_is_a_close(self):
        """The launcher looked between the two ends of a normal close: the worker was gone
        (its status was 1), the GUI still closing, and it reported "manager worker exited
        with status 1" and started both again."""
        self.baseline()
        debug = self.root / "manager/debug.log"
        debug.write_text("")
        debug.chmod(0o600)
        worker, gui = self.worker_and_gui(1, gui_closes=True)
        process = self.launch(worker, gui)
        try:
            self.assertEqual(process.wait(timeout=15), 0)
        finally:
            if process.poll() is None:
                process.kill()
                process.wait(timeout=10)
        self.assertFalse((self.root / "state/manager/crash.0").exists())
        self.assertEqual((self.root / "gui-starts").read_text(), "start\n")
        text = debug.read_text()
        self.assertIn("worker exited with status 1", text)  # it did end first
        self.assertLess(text.index("worker exited with status 1"), text.index("GUI closed"))
        self.assertIn("manager closed", text)

    def test_a_gui_slow_to_end_after_its_worker_is_a_close(self):
        """Closing, on a slow disk: the worker gone for 4 s, the GUI's pipe let go for the last
        2.5 of them. Reported as "manager worker exited", and started again."""
        self.baseline()
        worker, gui = self.worker_and_gui(1, gui_closes=True)
        text = gui.read_text()
        ending = "for _ in range(5):\n    os.write(3, b\"R\")\n    time.sleep(0.2)\n"
        self.assertTrue(text.endswith(ending))
        gui.write_text(text.replace(ending, ending.replace("5", "8")) +
                       "os.close(3)\nos.close(4)\ntime.sleep(2.5)\n")
        process = self.launch(worker, gui)
        try:
            self.assertEqual(process.wait(timeout=15), 0)
        finally:
            if process.poll() is None:
                process.kill()
                process.wait(timeout=10)
        self.assertFalse((self.root / "state/manager/crash.0").exists())
        self.assertEqual((self.root / "gui-starts").read_text(), "start\n")

    def test_worker_gone_under_a_gui_that_runs_on_is_the_workers_failure(self):
        self.baseline()
        worker, gui = self.worker_and_gui(7, gui_closes=False)
        process = self.launch(worker, gui)
        try:
            self.wait_for(lambda: (self.root / "state/manager/crash.0").exists(), timeout=15)
            self.wait_for(lambda: (self.root / "gui-starts").read_text() == "start\n" * 2)
            header = (self.root / "state/manager/crash.0").read_text().partition("\n\n")[0]
            self.assertIn("Ended: manager worker exited with status 7", header.splitlines())
        finally:
            process.send_signal(signal.SIGTERM)
            process.wait(timeout=15)

    def test_clean_close_during_trial_leaves_rollback_for_next_launch(self):
        self.baseline()
        self.upload(2)
        self.assertEqual(self.stage("update").returncode, 0)
        self.assert_gui_closes_without_restart()
        state = self.state()
        self.assertEqual((state["phase"], state["slot"], int(state["restarts"])), ("trial", "1", 0))

        (self.root / "gui-starts").unlink()
        self.assert_gui_closes_without_restart()
        state = self.state()
        self.assertEqual((state["phase"], state["slot"], int(state["sequence"])), ("stable", "0", 1))

    def test_gui_ending_before_ready_during_trial_is_a_close(self):
        # crash-intake#15: a trial GUI that ends with status 0 before its first
        # 'R' (LayerManager silent, another GUI running) was reported as a crash
        # and restarted. It is a close; the unconfirmed trial still rolls back.
        self.baseline()
        debug = self.root / "manager/debug.log"
        debug.write_text("")
        debug.chmod(0o600)
        self.upload(2)
        self.assertEqual(self.stage("update").returncode, 0)
        self.assert_gui_closes_without_restart(beats=0)
        state = self.state()
        self.assertEqual((state["phase"], state["slot"], int(state["restarts"])), ("trial", "1", 0))
        self.assertIn("GUI closed before it was ready", debug.read_text())

        (self.root / "gui-starts").unlink()
        self.assert_gui_closes_without_restart()
        state = self.state()
        self.assertEqual((state["phase"], state["slot"], int(state["sequence"])), ("stable", "0", 1))

    def test_interrupted_trial_rolls_back_before_launch(self):
        self.baseline()
        self.upload(2)
        self.assertEqual(self.stage("update").returncode, 0)
        self.assertEqual(run(STORE, self.root, "trial", 1).returncode, 0)
        process = self.launch(self.worker(True))
        try:
            self.wait_for(lambda: (self.root / "worker-started").exists())
            state = self.state()
            self.assertEqual((state["phase"], state["slot"], int(state["sequence"])), ("stable", "0", 1))
        finally:
            process.send_signal(signal.SIGTERM)
            process.wait(timeout=10)
            self.wait_for(lambda: (self.root / "worker-stopped").exists())

    def test_killed_supervisor_rolls_back_on_next_launch(self):
        self.baseline()
        self.upload(2)
        self.assertEqual(self.stage("update").returncode, 0)
        worker = self.worker(True)
        first = self.launch(worker)
        try:
            self.wait_for(lambda: (self.root / "worker-started").exists())
            self.assertEqual(self.state()["phase"], "trial")
            # Killed within the check (5 s), so before anything that takes as long.
            first.kill()
            first.wait(timeout=10)
            self.wait_for(lambda: (self.root / "worker-stopped").exists())
        finally:
            if first.poll() is None:
                first.kill()
                first.wait(timeout=10)
        (self.root / "worker-started").unlink()
        (self.root / "worker-stopped").unlink()
        second = self.launch(worker)
        try:
            self.wait_for(lambda: (self.root / "worker-started").exists())
            self.wait_for(lambda: self.state()["phase"] == "stable")
            state = self.state()
            self.assertEqual((state["phase"], state["slot"], int(state["sequence"])), ("stable", "0", 1))
            # One launcher at a time: another gives up after waiting for this one.
            duplicate = self.launch(worker)
            self.assertNotEqual(duplicate.wait(timeout=8), 0)
        finally:
            second.send_signal(signal.SIGTERM)
            second.wait(timeout=10)
            self.wait_for(lambda: (self.root / "worker-stopped").exists())

    def test_healthy_candidate_confirms_after_five_seconds(self):
        self.baseline()
        self.upload(2)
        self.assertEqual(self.stage("update").returncode, 0)
        started = time.monotonic()
        process = self.launch(self.worker(True))
        try:
            self.wait_for(lambda: (self.root / "worker-started").exists())
            self.assertEqual(self.state()["phase"], "trial")
            self.wait_for(lambda: self.state()["phase"] == "stable", timeout=18)
            self.assertGreaterEqual(time.monotonic() - started, 5)
            self.assertLess(time.monotonic() - started, 9)
            state = self.state()
            self.assertEqual((state["slot"], int(state["sequence"]), int(state["highwater"])), ("1", 2, 2))
        finally:
            if process.poll() is None:
                process.send_signal(signal.SIGTERM)
            process.wait(timeout=10)
            self.wait_for(lambda: (self.root / "worker-stopped").exists())

    def updating_gui(self):
        """A GUI that ends once for an approved manager update (status 3), the
        liveness line handed to the launcher; each records how it was started."""
        gui = Path(self.tmp.name) / "gui-updates"
        gui.write_text('''#!/usr/bin/python3
import fcntl, os, sys, time
root = sys.argv[sys.argv.index("--test-root") + 1]
slot = sys.argv[sys.argv.index("--slot") + 1]
handover = os.environ.get("NBT_MANAGER_HANDOVER", "-")
fcntl.lockf(4, fcntl.LOCK_SH | fcntl.LOCK_NB)
lock = os.open(root + "/manager/gui.lock", os.O_RDWR)
fcntl.lockf(lock, fcntl.LOCK_EX | fcntl.LOCK_NB, 1, 0)
def beat(pid):  # private, as the GUI's /dev/shmem line
    fd = os.open(root + "/gui-live", os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    os.write(fd, b"%d %d\\n" % (pid, int(time.monotonic() * 1000)))
    os.close(fd)
beat(os.getpid())
for _ in range(5):
    os.write(3, b"R")
    beat(os.getpid())
    time.sleep(0.2)
try:  # the launcher holds byte 1 once this GUI is ready
    fcntl.lockf(lock, fcntl.LOCK_EX | fcntl.LOCK_NB, 1, 1)
    byte1 = "free"
except OSError:
    byte1 = "held"
with open(root + "/gui-runs", "a") as output:
    output.write("slot=%s handover=%s byte1=%s\\n" % (slot, handover, byte1))
if not os.path.exists(root + "/gui-updated"):
    # Ends once the driver approved: the worker's request, or the test's word.
    while not (os.path.exists(root + "/state/manager/stage.request") or os.path.exists(root + "/gui-go")):
        os.write(3, b"R")
        beat(os.getpid())
        time.sleep(0.1)
    open(root + "/gui-updated", "w").close()
    beat(os.getppid())
    sys.exit(3)
while True:
    os.write(3, b"R")
    beat(os.getpid())
    time.sleep(0.2)
''')
        gui.chmod(0o700)
        return gui

    def gui_runs(self):
        runs = self.root / "gui-runs"
        return runs.read_text().splitlines() if runs.exists() else []

    def test_approved_phone_update_starts_at_once_with_idrive_kept(self):
        self.baseline()
        debug = self.root / "manager/debug.log"
        debug.write_text("")
        debug.chmod(0o600)
        self.upload(2)
        process = self.launch(self.worker(True), self.updating_gui())
        try:
            # What the worker leaves once the driver approved a release from a phone.
            self.wait_for(lambda: len(self.gui_runs()) == 1)
            digest = hashlib.sha256((self.path / "release-2").read_bytes()).hexdigest()
            request = self.root / "state/manager/stage.request"
            request.write_text(f"NBTSTAGE1\nsha256={digest}\n")
            request.chmod(0o600)
            self.wait_for(lambda: len(self.gui_runs()) == 2, timeout=15)
            # The new release on trial: the launcher let byte 1 go once it was ready.
            self.assertEqual(self.gui_runs(), ["slot=0 handover=- byte1=held",
                                               "slot=1 handover=1 byte1=free"])
            self.assertFalse(request.exists())
            state = self.state()
            self.assertEqual((state["phase"], state["slot"], int(state["sequence"])), ("trial", "1", 2))
            self.assertFalse((self.root / "state/manager/crash.0").exists())  # not a crash
            log = debug.read_text()
            self.assertIn("GUI closed for the manager update", log)
            self.assertIn("phone update staged", log)
            self.assertNotIn("update handover: iDrive released", log)
            self.assertNotIn("restart in", log)
        finally:
            process.send_signal(signal.SIGTERM)
            process.wait(timeout=10)

    def test_update_without_the_handover_releases_idrive(self):
        # A liveness line not handed to the launcher: the plugin took the
        # manager as gone, so the launcher lets iDrive go before the new GUI.
        self.baseline()
        debug = self.root / "manager/debug.log"
        debug.write_text("")
        debug.chmod(0o600)
        gui = self.updating_gui()
        gui.write_text(gui.read_text().replace("    beat(os.getppid())\n", ""))
        (self.root / "gui-go").write_text("")
        process = self.launch(self.worker(True), gui)
        try:
            self.wait_for(lambda: len(self.gui_runs()) == 2, timeout=15)
            self.assertEqual(self.gui_runs()[1], "slot=0 handover=- byte1=held")
            self.assertIn("update handover: iDrive released", debug.read_text())
        finally:
            process.send_signal(signal.SIGTERM)
            process.wait(timeout=10)

    def test_a_gui_silent_as_it_hands_idrive_over_comes_back_shown(self):
        # A display call that hangs: the GUI hands iDrive's hold over and ends 2 s later, the
        # launcher ends it after 3 s without a heartbeat. The launcher being first, it let iDrive
        # go and the new menu stayed hidden (CI, 1 Jan 2027).
        self.baseline()
        debug = self.root / "manager/debug.log"
        debug.write_text("")
        debug.chmod(0o600)
        gui = self.updating_gui()
        text = gui.read_text()
        ending = "    beat(os.getppid())\n    sys.exit(3)\n"
        self.assertIn(ending, text)
        gui.write_text(text.replace(ending, "    time.sleep(2)\n    beat(os.getppid())\n    time.sleep(60)\n"))
        (self.root / "gui-go").write_text("")
        process = self.launch(self.worker(True), gui)
        try:
            self.wait_for(lambda: len(self.gui_runs()) == 2, timeout=20)
            self.assertEqual(self.gui_runs()[1], "slot=0 handover=2 byte1=held")
            log = debug.read_text()
            self.assertIn("manager GUI heartbeat or lease lost; restart in", log)
            self.assertNotIn("iDrive released", log)
        finally:
            process.send_signal(signal.SIGTERM)
            process.wait(timeout=10)

    def test_a_gui_that_hands_idrive_over_only_as_it_is_ended_comes_back_shown(self):
        # It stood still until the launcher's order to end, and gave iDrive's hold over then.
        self.baseline()
        debug = self.root / "manager/debug.log"
        debug.write_text("")
        debug.chmod(0o600)
        gui = self.updating_gui()
        text = gui.read_text()
        ending = "    beat(os.getppid())\n    sys.exit(3)\n"
        self.assertIn(ending, text)
        gui.write_text(text.replace(ending, """    import signal
    def told(*_):
        beat(os.getppid())
        os._exit(3)
    signal.signal(signal.SIGTERM, told)
    time.sleep(60)
"""))
        (self.root / "gui-go").write_text("")
        process = self.launch(self.worker(True), gui)
        try:
            self.wait_for(lambda: len(self.gui_runs()) == 2, timeout=20)
            self.assertEqual(self.gui_runs()[1], "slot=0 handover=2 byte1=held")
            self.assertNotIn("iDrive released", debug.read_text())
        finally:
            process.send_signal(signal.SIGTERM)
            process.wait(timeout=10)

    def receive(self, data, size=None, digest=None, error=None):
        env = dict(os.environ, NBT_TEST_MANAGER_ROOT=str(self.root))
        if error:
            env["NBT_MANAGER_RECEIVE_ERROR"] = error
        size = len(data) if size is None else size
        digest = hashlib.sha256(data).hexdigest() if digest is None else digest
        return subprocess.run([LAUNCHER, "--stage-update", str(size), digest], input=data,
                              env=env, capture_output=True, timeout=15)

    def test_received_update_is_verified_before_replacing_upload(self):
        self.baseline()
        original = (self.root / "state/manager/release.upload").read_bytes()
        good = (self.path / "release-2").read_bytes()
        good_hash = hashlib.sha256(good).hexdigest()
        changed = bytearray(good)
        changed[-1] ^= 1
        for data, size, digest in ((good[:-1], len(good), good_hash),
                                   (good + b"x", len(good), good_hash),
                                   (bytes(changed), len(good), good_hash),
                                   (good, len(good), "0" * 64)):
            with self.subTest(size=len(data), digest=digest[:8]):
                self.assertNotEqual(self.receive(data, size, digest).returncode, 0)
                self.assertEqual((self.root / "state/manager/release.upload").read_bytes(), original)
                self.assertEqual(self.state()["phase"], "stable")
        result = self.receive(good)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout, b"PENDING\n")
        self.assertEqual((self.root / "state/manager/release.upload").read_bytes(), good)
        self.assertEqual(self.state()["phase"], "pending")

    def test_update_replaces_a_candidate_that_never_confirmed(self):
        # dev37 in the car: an update staged but never opened blocked the next
        # one ("manager state requires recovery"). Both a staged candidate and
        # a trial cut short give way to the newer upload.
        self.baseline()
        good = (self.path / "release-2").read_bytes()
        for phase in ("pending", "trial"):
            with self.subTest(phase=phase):
                self.assertEqual(self.receive(good).returncode, 0)
                if phase == "trial":
                    self.assertEqual(run(STORE, self.root, "trial", 1).returncode, 0)
                self.assertEqual(self.state()["phase"], phase)
                result = self.receive(good)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(result.stdout, b"PENDING\n")
                state = self.state()
                self.assertEqual((state["phase"], state["slot"], int(state["sequence"])), ("pending", "1", 2))
                self.assertEqual(int(state["highwater"]), 1)

    def test_update_keeps_the_candidate_when_the_known_good_slot_is_damaged(self):
        self.baseline()
        good = (self.path / "release-2").read_bytes()
        self.assertEqual(self.receive(good).returncode, 0)
        gui = self.root / "manager/slots/0/gui"
        gui.write_bytes(gui.read_bytes() + b"x")
        result = self.receive(good)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn(b"manager state requires recovery", result.stderr)
        self.assertEqual(self.state()["phase"], "pending")

    def test_receive_rejects_unsafe_temporary_path(self):
        self.baseline()
        data = (self.path / "release-2").read_bytes()
        (self.root / "state/manager/release.upload.next").symlink_to(self.victim)
        self.assertNotEqual(self.receive(data).returncode, 0)
        self.assertEqual(self.victim.read_text(), "unchanged")
        self.assertEqual(self.state()["phase"], "stable")

    def test_receive_write_flush_and_rename_failures_do_not_activate(self):
        self.baseline()
        data = (self.path / "release-2").read_bytes()
        upload = self.root / "state/manager/release.upload"
        for error in ("write", "flush", "rename", "barrier"):
            with self.subTest(error=error):
                previous = upload.read_bytes()
                self.assertNotEqual(self.receive(data, error=error).returncode, 0)
                if error != "barrier":
                    self.assertEqual(upload.read_bytes(), previous)
                self.assertEqual(self.state()["phase"], "stable")
                self.assertEqual((self.root / "manager/slots/0/gui").read_bytes(), (self.path / "gui-1").read_bytes())
        self.assertEqual(self.receive(data).returncode, 0)

    def test_installer_update_stage_refresh_then_open(self):
        from fake_hold import FakeHold
        from test_layer_manager import fake_layer_manager
        self.baseline()
        launcher = self.root / "manager/nbt-manager-launcher"
        shutil.copyfile(self.path / "launcher", launcher)
        launcher.chmod(0o700)
        hmi = Path(self.tmp.name) / "hmi-ro"
        (hmi / "Plugins/NbtManager").mkdir(parents=True, mode=0o755)
        for d in (hmi, hmi / "Plugins", hmi / "Plugins/NbtManager"):
            d.chmod(0o755)
        lm = fake_layer_manager(self.tmp.name, bound_after=1)
        hold = FakeHold(self.tmp.name).start()
        self.addCleanup(hold.stop)
        env = dict(os.environ, NBT_TEST_MANAGER_ROOT=str(self.root), NBT_TEST_HMI_ROOT=str(hmi),
                   NBT_TEST_MANAGER_GUI=str(GUI), NBT_TEST_MANAGER_WORKER=str(self.worker(True)),
                   NBT_TEST_CONFIRM_MS="150", **lm, **hold.env)
        initial_setup = run(LAUNCHER, "--refresh-setup", env=env)
        self.assertEqual((initial_setup.returncode, initial_setup.stdout), (0, b"REFRESHED plugin\n"),
                         initial_setup.stderr)
        good = self.bridge_release(2)
        self.assertEqual(self.receive(good).returncode, 0)
        refreshed = run(LAUNCHER, "--refresh-setup", env=env)
        self.assertEqual((refreshed.returncode, refreshed.stdout), (0, b"REFRESHED\n"), refreshed.stderr)
        process = subprocess.Popen([LAUNCHER, "--open"], env=env, stdout=subprocess.DEVNULL,
                                   stderr=subprocess.DEVNULL)
        try:
            state_file = Path(lm["NBT_FAKE_LM_STATE"])
            self.wait_for(lambda: state_file.exists() and json.loads(state_file.read_text())["order"] == [1290])
            self.wait_for(lambda: self.state()["phase"] == "stable" and self.state()["slot"] == "1", timeout=15)
        finally:
            process.send_signal(signal.SIGTERM)
            process.wait(timeout=15)
            self.wait_for(lambda: (self.root / "worker-stopped").exists())

    def test_gui_heartbeat_loss_records_stage_and_fault_in_crash_report(self):
        self.baseline()
        gui = Path(self.tmp.name) / "gui-stalls"
        gui.write_text('''#!/usr/bin/python3
import fcntl, os, pathlib, sys, time
root = pathlib.Path(sys.argv[sys.argv.index("--test-root") + 1])
ready_fd = int(sys.argv[sys.argv.index("--ready-fd") + 1])
lease_fd = int(sys.argv[sys.argv.index("--lease-fd") + 1])
fcntl.lockf(lease_fd, fcntl.LOCK_SH | fcntl.LOCK_NB)
first = root / "first-stalled"
if not first.exists():
    first.write_text("1\\n")
    (root / "gui-stage").write_text(f"{os.getpid()} closing.worker\\n")
    os.write(ready_fd, b"R")
    time.sleep(10)
else:
    (root / "restarted").write_text("1\\n")
    while True:
        os.write(ready_fd, b"R")
        time.sleep(0.5)
''')
        gui.chmod(0o700)
        process = self.launch(self.worker(True), gui)
        try:
            self.wait_for(lambda: (self.root / "restarted").exists(), timeout=15)
            text = (self.root / "state/manager/crash.0").read_text()
            header, _, body = text.partition("\n\n")
            self.assertIn("Ended: manager GUI heartbeat or lease lost", header.splitlines())
            self.assertIn("[manager] stage: closing.worker (heartbeat)", body)
        finally:
            if process.poll() is None:
                process.send_signal(signal.SIGTERM)
                process.wait(timeout=10)

    def test_a_unit_that_stood_still_keeps_its_gui(self):
        """Simulator, 0.54.3 (the report of crash-intake #46): nothing of the unit ran for
        more than 3 s, the launcher was the first to run again, and ended the healthy GUI."""
        self.baseline()
        debug = self.root / "manager/debug.log"
        debug.write_text("")
        debug.chmod(0o600)
        gui = Path(self.tmp.name) / "gui-beats"
        gui.write_text('''#!/usr/bin/python3
import fcntl, os, pathlib, sys, time
root = pathlib.Path(sys.argv[sys.argv.index("--test-root") + 1])
ready_fd = int(sys.argv[sys.argv.index("--ready-fd") + 1])
lease_fd = int(sys.argv[sys.argv.index("--lease-fd") + 1])
fcntl.lockf(lease_fd, fcntl.LOCK_SH | fcntl.LOCK_NB)
with open(root / "gui-pids", "a") as f:
    f.write(f"{os.getpid()}\\n")
while True:
    os.write(ready_fd, b"R")
    time.sleep(0.25)
''')
        gui.chmod(0o700)
        process = self.launch(self.worker(True), gui)
        pids = self.root / "gui-pids"
        try:
            self.wait_for(lambda: "GUI ready after" in debug.read_text())
            pid = int(pids.read_text())
            for stopped in range(2):
                os.kill(pid, signal.SIGSTOP)
                time.sleep(0.3)  # the launcher has read all its beats
                process.send_signal(signal.SIGSTOP)
                time.sleep(3.5)
                process.send_signal(signal.SIGCONT)
                time.sleep(0.5)
                os.kill(pid, signal.SIGCONT)
                self.wait_for(lambda: len(re.findall(r"away [3-9][0-9]{3} ms; the GUI's time limits start again",
                                                     debug.read_text())) == stopped + 1)
                time.sleep(0.5)
            self.assertEqual(pids.read_text(), f"{pid}\n")  # the same GUI all along
            self.assertFalse((self.root / "state/manager/crash.0").exists())
            os.kill(pid, signal.SIGSTOP)  # the GUI alone: it is what is silent
            self.wait_for(lambda: len(pids.read_text().split()) == 2)
            self.assertIn("manager GUI heartbeat or lease lost; restart in", debug.read_text())
        finally:
            process.send_signal(signal.SIGCONT)
            process.send_signal(signal.SIGTERM)
            process.wait(timeout=15)

    def held_up_gui_report(self, call, signal_word):
        """The crash report of the real GUI held up 4 s in one Screen call (`post`,
        `destroy`) after the plugin's `signal_word`: over the launcher's 3 s, then
        ending by itself within the 5 s its stop allows."""
        from fake_hold import FakeHold
        from test_layer_manager import fake_layer_manager
        self.baseline()
        debug = self.root / "manager/debug.log"
        debug.write_text("")
        debug.chmod(0o600)
        stall = Path(self.tmp.name) / "screen-stall"
        hold = FakeHold(self.tmp.name)
        env = dict(os.environ, NBT_TEST_MANAGER_ROOT=str(self.root), NBT_TEST_MANAGER_GUI=str(GUI),
                   NBT_TEST_MANAGER_WORKER=str(self.worker(True)), NBT_FAKE_SCREEN_STALL=str(stall),
                   **hold.env, **fake_layer_manager(self.tmp.name, bound_after=1))
        process = subprocess.Popen([LAUNCHER, "--open"], env=env, stdout=subprocess.DEVNULL,
                                   stderr=subprocess.DEVNULL)
        report = self.root / "state/manager/crash.0"
        try:
            self.wait_for(lambda: "GUI ready after" in debug.read_text())
            stall.write_text(call + " 4.0")
            hold.send(signal_word)
            self.wait_for(report.exists, timeout=15)
            self.wait_for(lambda: debug.read_text().count("GUI ready after") == 2)  # started again
        finally:
            process.send_signal(signal.SIGTERM)
            process.wait(timeout=15)
        text = report.read_text()
        self.assertIn("Ended: manager GUI heartbeat or lease lost", text.splitlines())
        self.assertIn("exit (", text)  # it ended by itself, not killed
        return [line for line in text.splitlines() if line.startswith("[manager] stage:")]

    # crash-intake #46: the launcher stops a GUI whose heartbeat is lost before it reads
    # the stage, so a GUI that came back and closed left a bare "closing.done".
    def test_heartbeat_lost_in_the_loop_names_the_step_the_gui_was_in(self):
        self.assertEqual(self.held_up_gui_report("post", "show"),
                         ["[manager] stage: closing.done (run.signal) (heartbeat)"])

    def test_heartbeat_lost_while_closing_names_the_step_the_gui_was_in(self):
        self.assertEqual(self.held_up_gui_report("destroy", "aside"),
                         ["[manager] stage: closing.done (closing.screen) (heartbeat)"])


if __name__ == "__main__":
    unittest.main()
