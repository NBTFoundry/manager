# SPDX-License-Identifier: MPL-2.0
from phone_client import SoftwarePhone
import scratch
import fcntl
import hashlib
import http.client
import os
import re
from pathlib import Path
import socket
import subprocess
import sys
import time
import tempfile
import unittest
from unittest import mock


ROOT = Path(__file__).resolve().parents[1]
PROBE = Path(os.environ.get("NBT_BUILD_DIR", ROOT / "build")) / "transaction-probe"
MANAGER = PROBE.parent / "manager-probe"
DAEMON = PROBE.parent / "managerd-test"
CLIENT = PROBE.parent / "client-probe"
PACK = ROOT / "tools/package.py"


def settled(command, waiting=("6",), timeout=10):
    """STATUS once the worker's job ended: a verification keeps state 6 (the
    upload received), a new application's copy state 3."""
    deadline = time.monotonic() + timeout
    while True:
        fields = command("STATUS").split("\t")
        if fields[1] not in waiting or time.monotonic() > deadline:
            return fields
        time.sleep(0.02)


def run(*args, env=None):
    return subprocess.run([str(a) for a in args], stdout=subprocess.PIPE,
                          stderr=subprocess.PIPE, check=False, env=env)


# Holds a file's whole-file write lock until killed, as another process would.
HOLD_LOCK = ("import fcntl, sys, time\nf = open(sys.argv[1], 'a+b')\nfcntl.lockf(f, fcntl.LOCK_EX)\n"
             "print('locked', flush=True)\ntime.sleep(60)\n")


class TransactionTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.keys = tempfile.TemporaryDirectory()
        cls.key = Path(cls.keys.name) / "key.pem"
        result = run("openssl", "genpkey", "-algorithm", "RSA", "-pkeyopt",
                     "rsa_keygen_bits:3072", "-out", cls.key)
        if result.returncode:
            raise RuntimeError(result.stderr.decode())
        cls.public = Path(cls.keys.name) / "public.pem"
        result = run("openssl", "pkey", "-in", cls.key, "-pubout", "-out", cls.public)
        if result.returncode:
            raise RuntimeError(result.stderr.decode())

    @classmethod
    def tearDownClass(cls):
        cls.keys.cleanup()

    def setUp(self):
        # Every package is checked against the apps key bundled with the manager.
        self.enterContext(mock.patch.dict(os.environ, {"NBT_TEST_APPS_KEY": str(self.public)}))
        self.tmp = scratch.Folder()
        self.root = Path(self.tmp.name) / "managed"
        for part in ("data/test", "apps/test/bin", "state/test", "trust/apps", "trust/keys"):
            (self.root / part).mkdir(parents=True, exist_ok=True, mode=0o700)
        for path in [self.root, *self.root.rglob("*")]:
            if path.is_dir():
                path.chmod(0o700)
        self.active = self.root / "apps/test/bin/app"
        self.state = self.root / "state/test"
        self.old = self.elf(b"old version")
        self.new = self.elf(b"new version")
        self.active.write_bytes(self.old)
        self.active.chmod(0o700)
        record = ("NBTSTATE1\nsequence=00000000000000000001\n"
                  "highwater=00000000000000000001\nversion=v1\n"
                  f"sha256={hashlib.sha256(self.old).hexdigest()}\n")
        self.write_private(self.state / "installed", record.encode())
        self.write_private(self.root / "trust/apps/test.conf", b"NBTAPP1\ncompat=demo-1\n")
        (self.root / "data/test/preferences").write_bytes(b"persistent app data")
        self.make_upload(self.new, 2)

    def tearDown(self):
        self.tmp.cleanup()

    @staticmethod
    def elf(content):
        out = bytearray(128)
        out[:7] = b"\x7fELF\x01\x01\x01"
        out[16:20] = b"\x02\x00\x28\x00"
        out[52:52 + len(content)] = content
        return bytes(out)

    @staticmethod
    def write_private(path, data):
        path.write_bytes(data)
        path.chmod(0o600)

    def make_upload(self, payload, sequence, *bridge_args):
        source = Path(self.tmp.name) / "source"
        source.write_bytes(payload)
        output = self.state / "upload"
        output.unlink(missing_ok=True)
        result = run("python3", PACK, "--app", "test", "--version", f"v{sequence}",
                     "--sequence", sequence, "--compat", "demo-1", "--key", self.key,
                     "--output", output, "--setting", f"background|Background color|blue|blue,red,v{sequence}",
                     *bridge_args, source)
        self.assertEqual(result.returncode, 0, result.stderr)
        output.chmod(0o600)

    def command(self, command, fault=None):
        env = os.environ.copy()
        if fault:
            env["NBT_TEST_FAULT"] = fault
        return run(PROBE, self.root, "test", command, env=env)

    def test_bridge_dependency_rejection_precedes_executable_changes(self):
        for args, reason in ((["--bridge", "1.28"], b"needs bridge 1.28"),
                             (["--bridge", "2.0"], b"does not serve"),
                             (["--bridge", "1.5", "--bridge-uses", "future"], b"not implemented"),
                             # older than this manager runs: an update must declare 1.5
                             (["--bridge", "1.4"], b"declares bridge 1.4; this manager runs 1.5 and later")):
            with self.subTest(args=args):
                self.make_upload(self.new, 2, *args)
                result = self.command("begin")
                self.assertEqual(result.returncode, 1, result.stderr)
                self.assertIn(reason, result.stderr)
                self.assertEqual(self.active.read_bytes(), self.old)
                self.assertFalse((self.state / "journal").exists())
                self.assertFalse(list(self.state.glob("tx-*")))

    def test_optional_gamepad_health_check_has_no_device_descriptor(self):
        self.make_upload(self.new, 2, "--bridge", "1.5", "--bridge-optional", "gamepad")
        self.assertEqual(self.command("begin").returncode, 0)
        environment = self.command("candidate-env")
        self.assertEqual(environment.returncode, 0, environment.stderr)
        self.assertIn(b"NBT_BRIDGE_CAPS=gamepad\n", environment.stdout)
        self.assertNotIn(b"NBT_GAMEPAD_FD=", environment.stdout)

    def test_bridge_grants_and_records_follow_transaction_recovery(self):
        self.make_upload(self.new, 2, "--bridge", "1.5", "--bridge-optional", "show,status")
        self.assertEqual(self.command("begin").returncode, 0)
        env = self.command("candidate-env")
        self.assertEqual(env.returncode, 0, env.stderr)
        self.assertIn(b"NBT_BRIDGE=1.27\nNBT_BRIDGE_CAPS=show,status\n", env.stdout)
        self.assertNotIn(b"NBT_STATUS_FD=", env.stdout)  # candidate has no user status channel
        self.assertNotIn(b"NBT_BRIDGE=", self.command("env").stdout)  # previous executable's record
        self.assertEqual(self.command("confirm", fault="confirmed").returncode, 91)
        self.assertEqual(self.command("recover").returncode, 0)
        expected = (self.state / "installed").read_bytes()
        self.assertTrue(expected.startswith(b"NBTSTATE2\n"))
        self.assertIn(b"bridge-optional=show,status\n", expected)
        self.assertIn(b"NBT_BRIDGE=1.27\n", self.command("env").stdout)
        # A failed candidate without the bridge must restore the declaration
        # with the executable, including after a restart in recovery itself.
        self.make_upload(self.old, 3)
        self.assertEqual(self.command("begin", fault="installed-rename").returncode, 91)
        self.assertEqual(self.command("recover", fault="recovery-restored").returncode, 91)
        self.assertEqual(self.command("recover").returncode, 0)
        self.assertEqual((self.state / "installed").read_bytes(), expected)
        self.assertEqual(self.active.read_bytes(), self.new)
        # A confirmed update may deliberately remove the dependency.
        self.assertEqual(self.command("begin").returncode, 0)
        self.assertNotIn(b"NBT_BRIDGE=", self.command("candidate-env").stdout)
        self.assertEqual(self.command("confirm").returncode, 0)
        self.assertTrue((self.state / "installed").read_bytes().startswith(b"NBTSTATE1\n"))

    def test_most_policy_is_signed_journaled_and_recorded(self):
        policy = "rx:05.00.621,sub:05.00.621,rx:E5.*.*,tx:82.00.*,ctl:E5.03"
        # The packager refuses a policy without `most`, `most` without a policy, and bad rules.
        for args in ((["--bridge", "1.1", "--bridge-most", policy]),
                     (["--bridge", "1.1", "--bridge-uses", "most"]),
                     (["--bridge", "1.1", "--bridge-uses", "most", "--bridge-most", "tx:*.*.*"]),
                     (["--bridge-most", policy])):
            with self.subTest(args=args):
                source = Path(self.tmp.name) / "source"
                source.write_bytes(self.new)
                result = run("python3", PACK, "--app", "test", "--version", "v9", "--sequence", 9, "--compat",
                             "demo-1", "--key", self.key, "--output", Path(self.tmp.name) / "refused", *args, source)
                self.assertNotEqual(result.returncode, 0)
                self.assertFalse((Path(self.tmp.name) / "refused").exists())
        self.make_upload(self.new, 2, "--bridge", "1.5", "--bridge-optional", "most", "--bridge-most", policy)
        self.assertEqual(self.command("begin").returncode, 0)
        self.assertTrue((self.state / "journal").read_bytes().startswith(b"NBTJ3\n"))
        self.assertIn(f"new_bridge-most={policy}\n".encode(), (self.state / "journal").read_bytes())
        env = self.command("candidate-env").stdout
        self.assertIn(b"NBT_BRIDGE_CAPS=most\n", env)
        self.assertNotIn(b"NBT_MOST_FD=", env)  # health checks get no MOST socket
        self.assertEqual(self.command("confirm").returncode, 0)
        record = (self.state / "installed").read_bytes()
        self.assertTrue(record.startswith(b"NBTSTATE3\n"))
        self.assertTrue(record.endswith(f"bridge-optional=most\nbridge-most={policy}\n".encode()))
        # Each version is used exactly when needed: a policy under NBTSTATE2, or
        # NBTSTATE3 without one, is not a record.
        for text in (record.replace(b"NBTSTATE3\n", b"NBTSTATE2\n"),
                     record.split(b"bridge-most=")[0].replace(b"bridge-optional=most", b"bridge-optional=")):
            with self.subTest(text=text[:10]):
                self.write_private(self.state / "installed", text)
                self.assertNotEqual(self.command("env").returncode, 0)
        self.write_private(self.state / "installed", record)
        # Removing the dependency returns to NBTSTATE1 through an NBTJ3 journal.
        self.make_upload(self.old, 3)
        self.assertEqual(self.command("begin").returncode, 0)
        self.assertTrue((self.state / "journal").read_bytes().startswith(b"NBTJ3\n"))
        self.assertEqual(self.command("confirm").returncode, 0)
        self.assertTrue((self.state / "installed").read_bytes().startswith(b"NBTSTATE1\n"))

    def test_files_policy_is_signed_journaled_and_recorded(self):
        policy = "sfc,smc|16|1024"
        # The packager refuses a policy without `files`, `files` without one,
        # a bad policy, and a bridge older than 1.5.
        for args in ((["--bridge", "1.5", "--bridge-files", policy]),
                     (["--bridge", "1.5", "--bridge-uses", "files"]),
                     (["--bridge", "1.5", "--bridge-uses", "files", "--bridge-files", "SFC|16|1024"]),
                     (["--bridge", "1.5", "--bridge-uses", "files", "--bridge-files", "sfc|16|8"]),
                     (["--bridge", "1.4", "--bridge-uses", "files", "--bridge-files", policy])):
            with self.subTest(args=args):
                source = Path(self.tmp.name) / "source"
                source.write_bytes(self.new)
                result = run("python3", PACK, "--app", "test", "--version", "v9", "--sequence", 9, "--compat",
                             "demo-1", "--key", self.key, "--output", Path(self.tmp.name) / "refused", *args, source)
                self.assertNotEqual(result.returncode, 0)
                self.assertFalse((Path(self.tmp.name) / "refused").exists())
        self.make_upload(self.new, 2, "--bridge", "1.5", "--bridge-uses", "files", "--bridge-files", policy)
        self.assertEqual(self.command("begin").returncode, 0)
        journal = (self.state / "journal").read_bytes()
        self.assertTrue(journal.startswith(b"NBTJ4\n"))
        self.assertIn(f"new_bridge-files={policy}\n".encode(), journal)
        self.assertEqual(self.command("confirm").returncode, 0)
        record = (self.state / "installed").read_bytes()
        self.assertTrue(record.startswith(b"NBTSTATE4\n"))
        self.assertTrue(record.endswith(f"bridge-uses=files\nbridge-optional=\nbridge-files={policy}\n".encode()))
        # A policy under another level, or level 4 without one, is not a record.
        for text in (record.replace(b"NBTSTATE4\n", b"NBTSTATE3\n"),
                     record.split(b"bridge-files=")[0].replace(b"bridge-uses=files", b"bridge-uses=")):
            with self.subTest(text=text[:10]):
                self.write_private(self.state / "installed", text)
                self.assertNotEqual(self.command("env").returncode, 0)
        self.write_private(self.state / "installed", record)
        # Removing the dependency returns to NBTSTATE1 through an NBTJ4 journal.
        self.make_upload(self.old, 3)
        self.assertEqual(self.command("begin").returncode, 0)
        self.assertTrue((self.state / "journal").read_bytes().startswith(b"NBTJ4\n"))
        self.assertEqual(self.command("confirm").returncode, 0)
        self.assertTrue((self.state / "installed").read_bytes().startswith(b"NBTSTATE1\n"))

    def test_car_data_and_network_policies_are_signed_journaled_and_recorded(self):
        cds, net = "driving.gear,sensors.PDCStatus", "tcp:5277@uap0+wfd0"
        # The packager refuses a policy without its capability, the capability
        # without a policy, a bad policy, and a bridge older than 1.6.
        for args in ((["--bridge", "1.6", "--bridge-cds", cds]),
                     (["--bridge", "1.6", "--bridge-optional", "net"]),
                     (["--bridge", "1.6", "--bridge-optional", "car-data", "--bridge-cds", "gear"]),
                     (["--bridge", "1.6", "--bridge-optional", "net", "--bridge-net", "tcp:5277@eth0"]),
                     (["--bridge", "1.5", "--bridge-optional", "car-data", "--bridge-cds", cds])):
            with self.subTest(args=args):
                source = Path(self.tmp.name) / "source"
                source.write_bytes(self.new)
                result = run("python3", PACK, "--app", "test", "--version", "v9", "--sequence", 9, "--compat",
                             "demo-1", "--key", self.key, "--output", Path(self.tmp.name) / "refused", *args, source)
                self.assertNotEqual(result.returncode, 0)
                self.assertFalse((Path(self.tmp.name) / "refused").exists())
        self.make_upload(self.new, 2, "--bridge", "1.6", "--bridge-optional", "hold,car-data,net",
                         "--bridge-cds", cds, "--bridge-net", net)
        self.assertEqual(self.command("begin").returncode, 0)
        journal = (self.state / "journal").read_bytes()
        self.assertTrue(journal.startswith(b"NBTJ5\n"))
        self.assertIn(f"new_bridge-cds={cds}\nnew_bridge-net={net}\n".encode(), journal)
        self.assertEqual(self.command("confirm").returncode, 0)
        record = (self.state / "installed").read_bytes()
        self.assertTrue(record.startswith(b"NBTSTATE5\n"))
        self.assertTrue(record.endswith(f"bridge-cds={cds}\nbridge-net={net}\n".encode()))
        # The policies under level 4 are not a record.
        self.write_private(self.state / "installed", record.replace(b"NBTSTATE5\n", b"NBTSTATE4\n"))
        self.assertNotEqual(self.command("env").returncode, 0)
        self.write_private(self.state / "installed", record)
        # Removing the dependency returns to NBTSTATE1 through an NBTJ5 journal.
        self.make_upload(self.old, 3)
        self.assertEqual(self.command("begin").returncode, 0)
        self.assertTrue((self.state / "journal").read_bytes().startswith(b"NBTJ5\n"))
        self.assertEqual(self.command("confirm").returncode, 0)
        self.assertTrue((self.state / "installed").read_bytes().startswith(b"NBTSTATE1\n"))

    def test_diagnostics_policy_is_signed_journaled_and_recorded(self):
        policy = "12:read+codes+clear,40:read"
        # Refused: a policy without its capability, the capability without a
        # policy, a bad policy (a class out of order) and a bridge before 1.8.
        for args in ((["--bridge", "1.8", "--bridge-diag", policy]),
                     (["--bridge", "1.8", "--bridge-optional", "diag"]),
                     (["--bridge", "1.8", "--bridge-optional", "diag", "--bridge-diag", "12:clear+read"]),
                     (["--bridge", "1.7", "--bridge-optional", "diag", "--bridge-diag", policy])):
            with self.subTest(args=args):
                source = Path(self.tmp.name) / "source"
                source.write_bytes(self.new)
                result = run("python3", PACK, "--app", "test", "--version", "v9", "--sequence", 9, "--compat",
                             "demo-1", "--key", self.key, "--output", Path(self.tmp.name) / "refused", *args, source)
                self.assertNotEqual(result.returncode, 0)
                self.assertFalse((Path(self.tmp.name) / "refused").exists())
        self.make_upload(self.new, 2, "--bridge", "1.8", "--bridge-optional", "diag", "--bridge-diag", policy)
        self.assertEqual(self.command("begin").returncode, 0)
        journal = (self.state / "journal").read_bytes()
        self.assertTrue(journal.startswith(b"NBTJ6\n"))
        self.assertIn(f"new_bridge-diag={policy}\n".encode(), journal)
        self.assertEqual(self.command("confirm").returncode, 0)
        record = (self.state / "installed").read_bytes()
        self.assertTrue(record.startswith(b"NBTSTATE6\n"))
        self.assertTrue(record.endswith(f"bridge-diag={policy}\n".encode()))
        # The policy under level 5 is not a record (a manager before 1.8 refuses it).
        self.write_private(self.state / "installed", record.replace(b"NBTSTATE6\n", b"NBTSTATE5\n"))
        self.assertNotEqual(self.command("env").returncode, 0)
        self.write_private(self.state / "installed", record)

    def test_someip_policy_is_signed_journaled_and_recorded(self):
        policy = "kombi:b006:0002-0004+0009,kombi:b00e:*"
        # Refused: a policy without its capability, the capability without a
        # policy, a bad policy (methods out of order) and a bridge before 1.18.
        for args in ((["--bridge", "1.18", "--bridge-someip", policy]),
                     (["--bridge", "1.18", "--bridge-optional", "someip"]),
                     (["--bridge", "1.18", "--bridge-optional", "someip", "--bridge-someip",
                       "kombi:b006:0004+0002"]),
                     (["--bridge", "1.17", "--bridge-optional", "someip", "--bridge-someip", policy])):
            with self.subTest(args=args):
                source = Path(self.tmp.name) / "source"
                source.write_bytes(self.new)
                result = run("python3", PACK, "--app", "test", "--version", "v9", "--sequence", 9, "--compat",
                             "demo-1", "--key", self.key, "--output", Path(self.tmp.name) / "refused", *args, source)
                self.assertNotEqual(result.returncode, 0)
                self.assertFalse((Path(self.tmp.name) / "refused").exists())
        self.make_upload(self.new, 2, "--bridge", "1.18", "--bridge-optional", "someip", "--bridge-someip", policy)
        self.assertEqual(self.command("begin").returncode, 0)
        journal = (self.state / "journal").read_bytes()
        self.assertTrue(journal.startswith(b"NBTJ8\n"))
        self.assertIn(f"new_bridge-someip={policy}\n".encode(), journal)
        self.assertEqual(self.command("confirm").returncode, 0)
        record = (self.state / "installed").read_bytes()
        self.assertTrue(record.startswith(b"NBTSTATE8\n"))
        self.assertTrue(record.endswith(f"bridge-someip={policy}\n".encode()))
        # The policy under level 7 is not a record (a manager before 1.18 refuses it).
        self.write_private(self.state / "installed", record.replace(b"NBTSTATE8\n", b"NBTSTATE7\n"))
        self.assertNotEqual(self.command("env").returncode, 0)
        self.write_private(self.state / "installed", record)

    def test_dsi_policy_is_signed_journaled_and_recorded(self):
        policy = "BSS_GAP.SGBluetoothGap:35.0:13+18+2e-2f:80000000-80000001,Voice.Audio:1.0:3-4:-"
        # Refused: a policy without its capability, the capability without a
        # policy, a bad policy (names out of order, the MOST server) and a
        # bridge before 1.19.
        for args in ((["--bridge", "1.19", "--bridge-dsi", policy]),
                     (["--bridge", "1.19", "--bridge-optional", "dsi"]),
                     (["--bridge", "1.19", "--bridge-optional", "dsi", "--bridge-dsi",
                       "Voice.Audio:1.0:3:-,BSS_GAP.SGBluetoothGap:35.0:13:-"]),
                     (["--bridge", "1.19", "--bridge-optional", "dsi", "--bridge-dsi",
                       "MOSTSubSystem.DSYSMOSTServer:4.5:2:-"]),
                     (["--bridge", "1.18", "--bridge-optional", "dsi", "--bridge-dsi", policy])):
            with self.subTest(args=args):
                source = Path(self.tmp.name) / "source"
                source.write_bytes(self.new)
                result = run("python3", PACK, "--app", "test", "--version", "v9", "--sequence", 9, "--compat",
                             "demo-1", "--key", self.key, "--output", Path(self.tmp.name) / "refused", *args, source)
                self.assertNotEqual(result.returncode, 0)
                self.assertFalse((Path(self.tmp.name) / "refused").exists())
        self.make_upload(self.new, 2, "--bridge", "1.19", "--bridge-optional", "dsi", "--bridge-dsi", policy)
        self.assertEqual(self.command("begin").returncode, 0)
        journal = (self.state / "journal").read_bytes()
        self.assertTrue(journal.startswith(b"NBTJ9\n"))
        self.assertIn(f"new_bridge-dsi={policy}\n".encode(), journal)
        self.assertEqual(self.command("confirm").returncode, 0)
        record = (self.state / "installed").read_bytes()
        self.assertTrue(record.startswith(b"NBTSTATE9\n"))
        self.assertTrue(record.endswith(f"bridge-dsi={policy}\n".encode()))
        # The policy under level 8 is not a record (a manager before 1.19 refuses it).
        self.write_private(self.state / "installed", record.replace(b"NBTSTATE9\n", b"NBTSTATE8\n"))
        self.assertNotEqual(self.command("env").returncode, 0)
        self.write_private(self.state / "installed", record)

    def test_tap_policy_is_signed_journaled_and_recorded(self):
        policy = "udp:30567@vlan73,udp:30568@vlan73"
        # Refused: a policy without its capability, the capability without a
        # policy, a bad policy and a bridge before 1.21; `wifi` and `spp`
        # before 1.21 too, `capture` before 1.22 or without `panel`.
        for args in ((["--bridge", "1.21", "--bridge-tap", policy]),
                     (["--bridge", "1.21", "--bridge-optional", "tap"]),
                     (["--bridge", "1.21", "--bridge-optional", "tap", "--bridge-tap", "udp:0@vlan73"]),
                     (["--bridge", "1.20", "--bridge-optional", "tap", "--bridge-tap", policy]),
                     (["--bridge", "1.20", "--bridge-optional", "wifi"]),
                     (["--bridge", "1.20", "--bridge-optional", "spp"]),
                     (["--bridge", "1.21", "--bridge-optional", "hold,panel,capture"]),
                     (["--bridge", "1.24", "--bridge-optional", "hud"]),
                     (["--bridge", "1.25", "--bridge-uses", "runner", "--bridge-optional", "hud"]),
                     (["--bridge", "1.22", "--bridge-optional", "hold,capture"])):
            with self.subTest(args=args):
                source = Path(self.tmp.name) / "source"
                source.write_bytes(self.new)
                result = run("python3", PACK, "--app", "test", "--version", "v9", "--sequence", 9, "--compat",
                             "demo-1", "--key", self.key, "--output", Path(self.tmp.name) / "refused", *args, source)
                self.assertNotEqual(result.returncode, 0)
                self.assertFalse((Path(self.tmp.name) / "refused").exists())
        self.make_upload(self.new, 2, "--bridge", "1.21", "--bridge-optional", "wifi,spp,tap", "--bridge-tap", policy)
        self.assertEqual(self.command("begin").returncode, 0)
        journal = (self.state / "journal").read_bytes()
        self.assertTrue(journal.startswith(b"NBTJ10\n"))
        self.assertIn(f"new_bridge-tap={policy}\n".encode(), journal)
        self.assertEqual(self.command("confirm").returncode, 0)
        record = (self.state / "installed").read_bytes()
        self.assertTrue(record.startswith(b"NBTSTATE10\n"))
        self.assertTrue(record.endswith(f"bridge-tap={policy}\n".encode()))
        self.assertEqual(self.command("env").returncode, 0)
        # The policy under level 9 is not a record (a manager before 1.21 refuses it).
        self.write_private(self.state / "installed", record.replace(b"NBTSTATE10\n", b"NBTSTATE9\n"))
        self.assertNotEqual(self.command("env").returncode, 0)
        self.write_private(self.state / "installed", record)

    def test_begin_then_confirm_and_replay(self):
        result = self.command("begin")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.active.read_bytes(), self.new)
        result = self.command("confirm")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn(b"sequence=00000000000000000002", (self.state / "installed").read_bytes())
        # The previous executable goes with the confirmation: each update
        # used to leave one for good (car, 0.13.0: the manager's partition
        # went from 368 to 65 MiB free, and a 45 MB update no longer fitted).
        self.assertFalse(list(self.state.glob("tx-*")))
        # The same release again installs as any other (0.20.2: any sequence).
        self.assertEqual(self.command("begin").returncode, 0)
        self.assertEqual(self.command("confirm").returncode, 0)
        self.assertEqual(self.active.read_bytes(), self.new)
        self.assertFalse(list(self.state.glob("tx-*")))

    def test_previous_versions_left_by_older_managers_are_removed(self):
        # What updates before 0.13.1 left: tx-<id>/old, one per update.
        left = []
        for i in range(3):
            folder = self.state / ("tx-%032x" % (i + 1))
            folder.mkdir(mode=0o700)
            self.write_private(folder / "old", b"an older version %d" % i)
            left.append(folder)
        stray = self.state / "tx-not-ours"
        stray.mkdir(mode=0o700)
        other = self.state / ("tx-%032x" % 99)
        other.mkdir(mode=0o700)
        self.write_private(other / "old", b"old")
        self.write_private(other / "something-else", b"kept")
        result = self.command("prune")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn(b"pruned=3", result.stdout)
        self.assertFalse(any(folder.exists() for folder in left))
        # Not a transaction's name, or not only its file: left alone.
        self.assertTrue(stray.is_dir())
        self.assertTrue((other / "something-else").exists())
        self.assertEqual(self.active.read_bytes(), self.old)
        # An update under way keeps its own: nothing is pruned beside a journal.
        self.assertEqual(self.command("begin").returncode, 0)
        self.assertEqual(len(list(self.state.glob("tx-*/old"))), 1)
        self.assertIn(b"pruned=0", self.command("prune").stdout)
        self.assertEqual(len(list(self.state.glob("tx-*/old"))), 1)
        self.assertEqual(self.command("recover").returncode, 0)
        self.assertEqual(self.active.read_bytes(), self.old)

    def test_an_update_first_makes_room(self):
        folder = self.state / ("tx-%032x" % 7)
        folder.mkdir(mode=0o700)
        self.write_private(folder / "old", b"x" * 4096)
        self.assertEqual(self.command("begin").returncode, 0)
        self.assertFalse(folder.exists())
        self.assertEqual(self.command("confirm").returncode, 0)
        self.assertFalse(list(self.state.glob("tx-*")))

    def test_failure_after_each_step_restores_old(self):
        for i, step in enumerate(("candidate", "prepared", "backed-up-rename", "backed-up",
                                  "installed-rename", "installed")):
            with self.subTest(step=step):
                if i:
                    self.tearDown()
                    self.setUp()
                result = self.command("begin", fault=step)
                self.assertEqual(result.returncode, 91, result.stderr)
                result = self.command("recover")
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(self.active.read_bytes(), self.old)
                self.assertIn(b"sequence=00000000000000000001", (self.state / "installed").read_bytes())

    def test_confirm_crash_completes_new_version(self):
        for i, step in enumerate(("confirmed", "recorded")):
            with self.subTest(step=step):
                if i:
                    self.tearDown()
                    self.setUp()
                self.assertEqual(self.command("begin").returncode, 0)
                self.assertEqual(self.command("confirm", fault=step).returncode, 91)
                result = self.command("recover")
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(self.active.read_bytes(), self.new)
                self.assertIn(b"sequence=00000000000000000002", (self.state / "installed").read_bytes())

    def test_recovery_refuses_unexpected_active_bytes(self):
        self.assertEqual(self.command("begin").returncode, 0)
        self.active.write_bytes(b"unexpected")
        self.assertEqual(self.command("recover").returncode, 1)
        self.assertEqual(self.active.read_bytes(), b"unexpected")
        self.assertEqual(len(list(self.state.glob("tx-*/old"))), 1)

    def test_repeated_failed_updates_recover_and_leave_nothing(self):
        self.assertEqual(self.command("begin").returncode, 0)
        self.assertEqual(self.command("confirm").returncode, 0)
        third = self.elf(b"third version")
        for _ in range(3):
            self.make_upload(third, 3)
            self.assertEqual(self.command("begin", fault="installed").returncode, 91)
            self.assertEqual(self.command("recover").returncode, 0)
            self.assertEqual(self.active.read_bytes(), self.new)
            self.assertFalse(list(self.state.glob("tx-*")))  # nothing piles up
            self.assertIn(b"sequence=00000000000000000002", (self.state / "installed").read_bytes())

    def test_corrupt_journal_cannot_introduce_destination(self):
        self.assertEqual(self.command("begin").returncode, 0)
        journal = self.state / "journal"
        data = journal.read_bytes()
        tx = next(line[3:] for line in data.splitlines() if line.startswith(b"tx="))
        journal.write_bytes(data.replace(b"tx=" + tx, b"tx=../../outside"))
        sentinel = Path(self.tmp.name) / "outside"
        sentinel.write_bytes(b"untouched")
        self.assertEqual(self.command("recover").returncode, 1)
        self.assertEqual(sentinel.read_bytes(), b"untouched")
        self.assertEqual(self.active.read_bytes(), self.new)

    def test_recovery_can_be_interrupted_and_repeated(self):
        for index, step in enumerate(("recovery-restored", "recovery-cleaned", "recovery-finished")):
            with self.subTest(step=step):
                if index:
                    self.tearDown()
                    self.setUp()
                self.assertEqual(self.command("begin").returncode, 0)
                self.assertEqual(self.command("recover", fault=step).returncode, 91)
                result = self.command("recover")
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(self.active.read_bytes(), self.old)
                self.assertIn(b"sequence=00000000000000000001", (self.state / "installed").read_bytes())

    def test_any_sequence_installs_and_highwater_keeps_the_highest(self):
        self.assertEqual(self.command("begin").returncode, 0)
        self.assertEqual(self.command("confirm").returncode, 0)
        # Older, then the same again, then forward to the one left.
        for payload, sequence in ((self.old, 1), (self.old, 1), (self.new, 2)):
            with self.subTest(sequence=sequence):
                self.make_upload(payload, sequence)
                result = self.command("begin")
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(self.command("confirm").returncode, 0)
                self.assertEqual(self.active.read_bytes(), payload)
                record = (self.state / "installed").read_bytes()
                self.assertIn(b"sequence=%020d" % sequence, record)
                self.assertIn(b"highwater=00000000000000000002", record)

    def test_manager_approval_health_and_running_state(self):
        for i, scenario in enumerate(("healthy", "running", "fail", "running-fail", "wrong-digest", "stop",
                                      "host-stuck", "reap-error", "stopping-approve", "watch", "watch-cancel",
                                      "watch-expire", "watch-unopened")):
            with self.subTest(scenario=scenario):
                if i:
                    self.tearDown()
                    self.setUp()
                package = Path(self.tmp.name) / "package"
                (self.state / "upload").rename(package)
                result = run(MANAGER, self.root, package, scenario)
                self.assertEqual(result.returncode, 0, result.stderr)
                expected = self.old if scenario in ("fail", "running-fail", "wrong-digest", "stop", "host-stuck",
                                                    "watch-cancel", "watch-expire", "watch-unopened") else self.new
                self.assertEqual(self.active.read_bytes(), expected)
                self.assertEqual((self.root / "data/test/preferences").read_bytes(), b"persistent app data")
                # A confirmed installation replaces the declared settings; any
                # other outcome keeps the previous declaration (none here).
                schema = self.state / "settings.schema"
                if expected == self.new:
                    self.assertEqual(schema.read_text(),
                                     "NBTSETTINGS1\nsetting=background|Background color|blue|blue,red,v2\n")
                    self.assertEqual(schema.stat().st_mode & 0o777, 0o600)
                else:
                    self.assertFalse(schema.exists())
                self.assertFalse((self.state / "settings.schema.next").exists())

    def test_an_older_version_from_the_phone_is_reviewed_and_installed(self):
        """Regression: the phone's Versions page offers older releases, but the
        upload was refused ("version v1 is not newer than the installed v2")
        before the car's review, although the installation takes any version."""
        self.write_private(self.state / "installed", (
            "NBTSTATE1\nsequence=00000000000000000003\nhighwater=00000000000000000003\nversion=v3\n"
            f"sha256={hashlib.sha256(self.old).hexdigest()}\n").encode())
        for sequence in (2, 1, 3):  # back, further back, and forward again
            with self.subTest(sequence=sequence):
                payload = self.elf(b"version %d" % sequence)
                package = Path(self.tmp.name) / "package"
                package.write_bytes(self.package_for("test", sequence, payload=payload))
                (self.state / "upload").unlink(missing_ok=True)
                result = run(MANAGER, self.root, package, "healthy")
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(self.active.read_bytes(), payload)
                record = (self.state / "installed").read_bytes()
                self.assertIn(b"\nsequence=%020d\nhighwater=%020d\nversion=v%d\n" % (sequence, 3, sequence), record)
                self.assertEqual((self.root / "data/test/preferences").read_bytes(), b"persistent app data")

    def test_daemon_browser_session_and_in_car_approval_boundary(self):
        self.daemon_install("Update failed; previous application restored")

    def test_install_under_the_launchers_operation_lock(self):
        # The launcher holds it as long as the manager runs; here the test is
        # the worker's parent. dev35 in the car: "cannot install verified package".
        (self.root / "state/manager").mkdir(mode=0o700)
        lock = self.root / "state/manager/operation.lock"
        with open(lock, "a+b") as held:
            lock.chmod(0o600)
            fcntl.lockf(held, fcntl.LOCK_EX | fcntl.LOCK_NB)
            self.daemon_install("Update failed; previous application restored")

    def test_install_waits_for_another_holder_of_the_operation_lock(self):
        (self.root / "state/manager").mkdir(mode=0o700)
        lock = self.root / "state/manager/operation.lock"
        lock.touch(mode=0o600)
        holder = subprocess.Popen([sys.executable, "-c", HOLD_LOCK, str(lock)], stdout=subprocess.PIPE)
        try:
            self.assertEqual(holder.stdout.readline(), b"locked\n")
            self.daemon_install("cannot install verified package")
        finally:
            holder.kill()
            holder.communicate()

    def daemon_install(self, outcome):
        (self.root / "state/manager").mkdir(mode=0o700, exist_ok=True)
        package = (self.state / "upload").read_bytes()
        parent, child = socket.socketpair()
        try:
            parent.sendall(b"x")
            child.recv(1)
        except PermissionError:
            parent.close()
            child.close()
            self.skipTest("sandbox blocks local socket traffic")
        parent.settimeout(5)
        daemon = subprocess.Popen([DAEMON, "--control-fd", str(child.fileno()), "--root", self.root],
                                  pass_fds=(child.fileno(),), stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        child.close()
        stream = parent.makefile("rb")

        def command(line):
            parent.sendall(line.encode() + b"\n")
            return stream.readline().decode().rstrip("\n")

        try:
            self.assertEqual(command("STATUS"), "ERR protocol-version")
            self.assertEqual(command("HELLO 2"), "ERR protocol-version")
            self.assertEqual(command("HELLO 1"), "HELLO\t1")
            fields = command("SESSION test lo 0").split("\t")
            self.assertEqual(fields[0], "SESSION")
            host = fields[1]
            phone = SoftwarePhone(self.tmp.name)
            phone.pair(command, host)
            self.assertEqual(phone.http(host, "POST", "/upload", package)[0], 400)
            self.assertEqual(phone.request(host, "POST", "/v1/upload", package, bad_signature=True)[0], 403)
            status, body = phone.request(host, "POST", "/v1/upload", package)
            self.assertEqual((status, body), (202, b"STATUS\twaiting\tChecking the package\n"))
            fields = settled(command)
            self.assertEqual(fields[0:5], ["STATUS", "2", "test", "v1", "v2"])
            self.assertEqual(fields[6], hashlib.sha256(package).hexdigest())
            self.assertEqual(phone.http(host, "POST", "/v1/approve", b"")[0], 400)
            self.assertEqual(command("APPROVE " + "0" * 64 + " normal"), "ERR install")
            self.assertEqual(self.active.read_bytes(), self.old)
            # The fixture is an ARM ELF, so a Linux host cannot run it. Approval
            # returns at once; the failed candidate start restores the previous
            # executable and is reported through STATUS.
            self.assertEqual(command("APPROVE " + fields[6] + " normal"), "OK installing")
            self.assertEqual(command("APPROVE " + fields[6] + " normal"), "ERR install")
            fields = settled(command, ("3",))  # the copy runs on the worker's job
            self.assertEqual(fields[1], "5", fields)
            self.assertEqual(fields[7], outcome)
            self.assertEqual(self.active.read_bytes(), self.old)
            if outcome.endswith("previous application restored"):
                # The health check's run is in the application's log, as a host's is.
                log = (self.state / "output.log").read_text()
                self.assertIn(" install check of v2", log)
                self.assertRegex(log, r"install check (failed|of v2: cannot start)")
            else:  # refused before any check
                self.assertFalse((self.state / "output.log").exists())
            # Whatever the outcome, nothing of the try stays: not the package
            # that was sent, not a copy of either version.
            self.assertFalse((self.state / "upload").exists())
            self.assertFalse((self.root / "state/manager/session.upload").exists())
            self.assertFalse(list(self.state.glob("tx-*")))
            self.assertFalse(list((self.root / "apps/test/bin").glob(".candidate-*")))
            self.assertEqual(command("QUIT"), "OK")
            _, stderr = daemon.communicate(timeout=5)
            self.assertEqual(daemon.returncode, 0, stderr)
        finally:
            stream.close()
            parent.close()
            if daemon.poll() is None:
                daemon.kill()
                daemon.communicate()

    def package_for(self, app, sequence=2, key=None, payload=None, extra=()):
        source = Path(self.tmp.name) / "source"
        source.write_bytes(payload or self.new)
        output = Path(self.tmp.name) / f"{app}-{sequence}.nbt"
        output.unlink(missing_ok=True)
        result = run("python3", PACK, "--app", app, "--version", f"v{sequence}", "--sequence", sequence,
                     "--compat", "demo-1", "--key", key or self.key, "--output", output, *extra, source)
        self.assertEqual(result.returncode, 0, result.stderr)
        return output.read_bytes()

    def test_a_developer_keys_application_and_why_one_is_refused(self):
        """Manager #21: a tester's package refused as "not signed by a key this car trusts", and
        nothing in the log to tell a wrong file from a key that could not be read."""
        self.developers_applications({})

    def test_a_unit_without_a_temporary_folder_still_checks_signatures(self):
        """Manager #21, an NBT whose /tmp cannot be used: every package was refused as "not signed
        by a key this car trusts", because each key first went to a file of tmpfile()'s."""
        source, broken = Path(self.tmp.name) / "no_tmp.c", Path(self.tmp.name) / "no_tmp.so"
        source.write_text("#include <errno.h>\n#include <stdio.h>\n"
                          "FILE *tmpfile(void) { errno = ENOENT; return NULL; }\n"
                          "FILE *tmpfile64(void) { errno = ENOENT; return NULL; }\n")
        built = run("cc", "-shared", "-fPIC", "-o", broken, source)
        self.assertEqual(built.returncode, 0, built.stderr)
        # A sanitizer wants to be loaded first: it then says so and goes on.
        asan = os.environ.get("ASAN_OPTIONS", "")
        self.developers_applications({"LD_PRELOAD": str(broken),
                                      "ASAN_OPTIONS": f"{asan}:verify_asan_link_order=0".lstrip(":")})

    def developers_applications(self, environment):
        (self.root / "state/manager").mkdir(mode=0o700)
        (self.state / "upload").unlink()
        folder = self.root / "trust/developers"
        folder.mkdir(mode=0o700, parents=True, exist_ok=True)

        def developer(name):
            key = Path(self.tmp.name) / f"{name}.pem"
            self.assertEqual(run("openssl", "genpkey", "-algorithm", "RSA", "-pkeyopt", "rsa_keygen_bits:3072",
                                 "-out", key).returncode, 0)
            der = subprocess.run(["openssl", "pkey", "-in", str(key), "-pubout", "-outform", "DER"],
                                 capture_output=True, check=True).stdout
            return key, hashlib.sha256(der).hexdigest(), f"NBTDEV1\nname={name}\nkey={der.hex()}\nadded=1798800000\n"

        def trust(key_id, text):
            record = folder / f"{key_id}.conf"
            record.write_text(text)
            record.chmod(0o600)
            return record

        key, key_id, text = developer("Bench")
        stranger = developer("Stranger")[0]
        trust(key_id, text)
        (self.root / "manager").mkdir(mode=0o700, exist_ok=True)
        log = self.root / "manager/debug.log"
        log.write_text("")
        log.chmod(0o600)
        parent, child = socket.socketpair()
        try:
            parent.sendall(b"x")
            child.recv(1)
        except PermissionError:
            parent.close()
            child.close()
            self.skipTest("sandbox blocks local socket traffic")
        parent.settimeout(5)
        daemon = subprocess.Popen([DAEMON, "--control-fd", str(child.fileno()), "--root", self.root],
                                  pass_fds=(child.fileno(),), stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                  env=dict(os.environ, NBT_TEST_FIREWALL_LOG=str(Path(self.tmp.name) / "fw"),
                                           **environment))
        child.close()
        stream = parent.makefile("rb")
        phone = SoftwarePhone(self.tmp.name)
        paired = []

        def command(line):
            parent.sendall(line.encode() + b"\n")
            return stream.readline().decode().rstrip("\n")

        def verdict(app, signed_with):
            """The worker's word on a new application from the phone; (fields, its new log lines)."""
            before = len(log.read_text())
            host = command("SESSION lo 0").split("\t")[1]
            if not paired:
                phone.pair(command, host)
                paired.append(True)
            body = self.package_for(app, key=signed_with)
            self.assertEqual(phone.request(host, "POST", "/v1/upload", body)[0], 202)
            return settled(command), log.read_text()[before:], hashlib.sha256(body).hexdigest()

        try:
            self.assertEqual(command("HELLO 1"), "HELLO\t1")
            fields, said, _ = verdict("mine", key)
            self.assertEqual(fields[0:3], ["STATUS", "2", "mine"], said)
            self.assertEqual(command("APPROVE " + fields[6] + " normal"), "OK installing")
            self.assertEqual(settled(command, ("3",))[7], "Application installed")
            self.assertNotIn("signature:", said)
            # Another developer's: each key tried, and the file as the car received it.
            fields, said, digest = verdict("theirs", stranger)
            self.assertEqual(fields[7], "Package rejected: not signed by a key this car trusts")
            self.assertIn(f"signature: not developer key {key_id[:8]}'s", said)
            self.assertIn(f"SHA-256 {digest}", said)
            # A damaged record beside it: the good key still counts, and a refusal names the other.
            broken = trust("0" * 64, "NBTDEV1\n")
            fields, said, _ = verdict("again", key)
            self.assertEqual(fields[0:3], ["STATUS", "2", "again"], said)
            self.assertEqual(command("APPROVE " + fields[6] + " normal"), "OK installing")
            self.assertEqual(settled(command, ("3",))[7], "Application installed")
            fields, said, _ = verdict("theirs", stranger)
            self.assertEqual(fields[7], "Package rejected: not signed by a key this car trusts")
            self.assertIn(f"signature: not developer key {key_id[:8]}'s", said)
            self.assertIn(f"signature: a developer key left aside, unreadable: {broken.name}", said)
            self.assertNotIn(text.split("key=")[1][:40], log.read_text())
            self.assertEqual(command("QUIT"), "OK")
            _, stderr = daemon.communicate(timeout=5)
            self.assertEqual(daemon.returncode, 0, stderr)
        finally:
            stream.close()
            parent.close()
            if daemon.poll() is None:
                daemon.kill()
                daemon.communicate()

    def test_generic_session_takes_the_application_from_the_package(self):
        (self.root / "state/manager").mkdir(mode=0o700)
        (self.state / "upload").unlink()
        staging = self.root / "state/manager/session.upload"
        parent, child = socket.socketpair()
        try:
            parent.sendall(b"x")
            child.recv(1)
        except PermissionError:
            parent.close()
            child.close()
            self.skipTest("sandbox blocks local socket traffic")
        parent.settimeout(5)
        firewall = Path(self.tmp.name) / "firewall.log"
        daemon = subprocess.Popen([DAEMON, "--control-fd", str(child.fileno()), "--root", self.root],
                                  pass_fds=(child.fileno(),), stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                  env=dict(os.environ, NBT_TEST_FIREWALL_LOG=str(firewall)))
        child.close()
        stream = parent.makefile("rb")

        def command(line):
            parent.sendall(line.encode() + b"\n")
            return stream.readline().decode().rstrip("\n")

        phone = SoftwarePhone(self.tmp.name)
        paired = False
        def upload(body):
            nonlocal paired
            fields = command("SESSION lo 0").split("\t")
            self.assertEqual(fields[0], "SESSION", fields)
            host = fields[1]
            if not paired:
                phone.pair(command, host)
                paired = True
            return phone.request(host, "POST", "/v1/upload", body)

        try:
            self.assertEqual(command("HELLO 1"), "HELLO\t1")
            # A new application not signed with the apps key: refused, nothing kept.
            forger = Path(self.tmp.name) / "forger.pem"
            self.assertEqual(run("openssl", "genpkey", "-algorithm", "RSA", "-pkeyopt", "rsa_keygen_bits:3072",
                                 "-out", forger).returncode, 0)
            # Verified on the worker's job: accepted for checking, then refused.
            self.assertEqual(upload(self.package_for("forged", key=forger))[0], 202)
            fields = settled(command)
            self.assertEqual(fields[1], "5")
            self.assertTrue(fields[7].startswith("Package rejected: "), fields)
            self.assertFalse(staging.exists())
            self.assertFalse((self.root / "state/forged").exists())
            # A new application signed with the apps key: verified, nothing
            # installed until it is approved, then installed from scratch.
            other = self.package_for("other")
            self.assertEqual(upload(other), (202, b"STATUS\twaiting\tChecking the package\n"))
            fields = settled(command)
            self.assertEqual(fields[0:5], ["STATUS", "2", "other", "-", "v2"])
            self.assertTrue(staging.exists())
            self.assertFalse((self.root / "state/other").exists())
            self.assertEqual(command("APPROVE " + fields[6] + " normal"), "OK installing")
            fields = settled(command, ("3",))
            self.assertEqual(fields[1:4] + fields[7:], ["4", "other", "v2", "Application installed"])
            self.assertEqual(command("LIST"), "APPS\t2\tother\ttest")
            self.assertEqual((self.root / "apps/other/bin/app").read_bytes(), self.new)
            self.assertEqual((self.root / "trust/apps/other.conf").read_text(), "NBTAPP1\ncompat=demo-1\n")
            self.assertFalse(staging.exists())
            # Not a package at all.
            self.assertEqual(upload(b"x" * 600)[0], 400)
            self.assertEqual(command("STATUS").split("\t")[7], "Package rejected: not an NBT Manager package")
            self.assertFalse(staging.exists())
            # Another head unit's says so.
            x86 = bytearray(self.new)
            x86[18:20] = b"\x03\x00"  # e_machine: EM_386
            foreign = self.package_for("foreign", payload=bytes(x86), extra=("--platform", "qnx6.5-x86"))
            self.assertEqual(upload(foreign)[0], 400)
            self.assertEqual(command("STATUS").split("\t")[7],
                             "Package rejected: this application is for another head unit")
            self.assertFalse(staging.exists())
            # The manager itself is never a session application.
            self.assertEqual(upload(self.package_for("manager"))[0], 400)
            self.assertFalse(staging.exists())
            # The installed version again reaches the car's review too.
            self.assertEqual(upload(self.package_for("test", sequence=1))[0], 202)
            self.assertEqual(settled(command)[0:5], ["STATUS", "2", "test", "v1", "v1"])
            self.assertEqual(command("CANCEL"), "OK")
            self.assertFalse((self.state / "upload").exists())
            # A package for the provisioned application selects it and verifies.
            package = self.package_for("test")
            self.assertEqual(upload(package), (202, b"STATUS\twaiting\tChecking the package\n"))
            fields = settled(command)
            self.assertEqual(fields[0:5], ["STATUS", "2", "test", "v1", "v2"])
            self.assertEqual(fields[6], hashlib.sha256(package).hexdigest())
            self.assertFalse(staging.exists())
            self.assertTrue((self.state / "upload").exists())
            # Cancel discards it; an app-bound SESSION still works.
            self.assertEqual(command("CANCEL"), "OK")
            self.assertFalse((self.state / "upload").exists())
            self.assertEqual(command("SESSION test lo 0").split("\t")[0], "SESSION")
            self.assertEqual(command("STATUS").split("\t")[1:3], ["1", "test"])
            self.assertEqual(command("SESSION lo"), "ERR invalid-command")
            self.assertEqual(command("QUIT"), "OK")
            _, stderr = daemon.communicate(timeout=5)
            self.assertEqual(daemon.returncode, 0, stderr)
            # The packet filter rule exists only while a session listens: one
            # cleanup at start, then each open is followed by its removal.
            calls = firewall.read_text().splitlines()
            self.assertEqual(calls[0], "close", calls)
            opens, closes = calls[1::2], calls[2::2]
            self.assertEqual(len(opens), 8, calls)  # eight sessions above
            self.assertTrue(all(re.fullmatch(r"open lo 127\.0\.0\.1 [1-9][0-9]*", line) for line in opens), calls)
            self.assertEqual(closes, ["close"] * len(opens), calls)
        finally:
            stream.close()
            parent.close()
            if daemon.poll() is None:
                daemon.kill()
                daemon.communicate()

    def test_the_worker_answers_while_a_package_is_verified(self):
        # The GUI pings the worker every second with a 2 s timeout: verification
        # and copies run on the worker's job, and the loop answers meanwhile.
        (self.root / "state/manager").mkdir(mode=0o700)
        (self.state / "upload").unlink()
        (self.root / "manager").mkdir(mode=0o700, exist_ok=True)
        (self.root / "manager/debug.log").touch(mode=0o600)  # the debug log is on
        parent, child = socket.socketpair()
        try:
            parent.sendall(b"x")
            child.recv(1)
        except PermissionError:
            parent.close()
            child.close()
            self.skipTest("sandbox blocks local socket traffic")
        parent.settimeout(5)
        daemon = subprocess.Popen([DAEMON, "--control-fd", str(child.fileno()), "--root", self.root],
                                  pass_fds=(child.fileno(),), stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                  env=dict(os.environ, NBT_TEST_TASK_DELAY_MS="1500"))
        child.close()
        stream = parent.makefile("rb")

        def command(line):
            parent.sendall(line.encode() + b"\n")
            return stream.readline().decode().rstrip("\n")

        try:
            self.assertEqual(command("HELLO 1"), "HELLO\t1")
            host = command("SESSION lo 0").split("\t")[1]
            phone = SoftwarePhone(self.tmp.name)
            phone.pair(command, host)
            started = time.monotonic()
            self.assertEqual(phone.request(host, "POST", "/v1/upload", self.package_for("test")),
                             (202, b"STATUS\twaiting\tChecking the package\n"))
            fields = command("STATUS").split("\t")
            self.assertEqual(fields[1:3] + fields[7:], ["6", "test", "Checking the package"])
            self.assertEqual(command("LIST"), "APPS\t1\ttest")
            self.assertEqual(command("SESSION lo 0"), "ERR session")
            self.assertLess(time.monotonic() - started, 1.0)
            fields = settled(command)
            self.assertEqual(fields[0:5], ["STATUS", "2", "test", "v1", "v2"])
            self.assertGreaterEqual(time.monotonic() - started, 1.5)
            # A CANCEL during a verification applies once it ends.
            host = command("SESSION lo 0").split("\t")[1]
            self.assertEqual(phone.request(host, "POST", "/v1/upload", self.package_for("test"))[0], 202)
            self.assertEqual(command("CANCEL"), "OK")
            fields = settled(command)
            self.assertEqual([fields[1], fields[7]], ["0", "Session closed"])
            self.assertFalse((self.state / "upload").exists())
            self.assertEqual(command("QUIT"), "OK")
            _, stderr = daemon.communicate(timeout=5)
            self.assertEqual(daemon.returncode, 0, stderr)
            debug = (self.root / "manager/debug.log").read_text()
            self.assertRegex(debug, r"verification test: 1[5-9][0-9]{2} ms")
            # Where the root really is (the car's mount table shows no /var).
            self.assertRegex(debug, r"storage \S+: \S+ on \S+ at \S+, real path /\S+; "
                                    r"\d+ MiB free of \d+ MiB; /var is a ")
        finally:
            stream.close()
            parent.close()
            if daemon.poll() is None:
                daemon.kill()
                daemon.communicate()

    def test_an_update_run_is_approved_once(self):
        # "Update all" from a phone: the driver approves the run's first
        # package; its other updates install without another review.
        (self.root / "state/manager").mkdir(mode=0o700)
        (self.state / "upload").unlink()
        parent, child = socket.socketpair()
        try:
            parent.sendall(b"x")
            child.recv(1)
        except PermissionError:
            parent.close()
            child.close()
            self.skipTest("sandbox blocks local socket traffic")
        parent.settimeout(5)
        daemon = subprocess.Popen([DAEMON, "--control-fd", str(child.fileno()), "--root", self.root],
                                  pass_fds=(child.fileno(),), stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        child.close()
        stream = parent.makefile("rb")

        def command(line):
            parent.sendall(line.encode() + b"\n")
            return stream.readline().decode().rstrip("\n")

        phone = SoftwarePhone(self.tmp.name)

        def send(sequence):
            host = command("SESSION lo 0").split("\t")[1]
            self.assertEqual(phone.request(host, "POST", "/v1/upload", self.package_for("test", sequence))[0], 202)
            return settled(command)

        def announce(count):
            host = command("SESSION lo 0").split("\t")[1]
            reply = phone.request(host, "POST", "/v1/companion/event", b"manager\tupdate-all\t" + count + b"\n")
            self.assertEqual(command("CANCEL"), "OK")
            return reply

        try:
            self.assertEqual(command("HELLO 1"), "HELLO\t1")
            phone.pair(command, command("SESSION lo 0").split("\t")[1])
            self.assertEqual(command("CANCEL"), "OK")
            for bad in (b"1", b"17", b"02", b"x", b""):
                self.assertEqual(announce(bad)[0], 400, bad)
            self.assertEqual(announce(b"2"), (200, b"OK\n"))
            # The first is reviewed, and says where it stands in the run.
            fields = send(2)
            self.assertEqual(fields[0:5] + fields[8:], ["STATUS", "2", "test", "v1", "v2", "-", "perm:0:0", "run:1:2"])
            self.assertEqual(command("APPROVE " + fields[6] + " normal"), "OK installing")
            # (An ARM fixture on this host: the candidate cannot start and the
            # previous version comes back. The approval was given all the same.)
            self.assertEqual(settled(command, ("3",))[1], "5")
            # The second installs at once: never state 2.
            fields = send(3)
            self.assertIn(fields[1], ("3", "5"), fields)
            if fields[1] == "3":
                self.assertEqual(fields[10], "run:2:2")
            self.assertEqual(settled(command, ("3",))[1], "5")
            # The run is over: a third package is reviewed as always.
            fields = send(4)
            self.assertEqual((fields[1], len(fields)), ("2", 8), fields)
            self.assertEqual(command("CANCEL"), "OK")
            # A run the driver refuses at its first package ends there.
            self.assertEqual(announce(b"3"), (200, b"OK\n"))
            fields = send(5)
            self.assertEqual((fields[1], fields[10]), ("2", "run:1:3"))
            self.assertEqual(command("CANCEL"), "OK")
            fields = send(6)
            self.assertEqual((fields[1], len(fields)), ("2", 8), fields)
            self.assertEqual(command("CANCEL"), "OK")
            self.assertEqual(command("QUIT"), "OK")
            _, stderr = daemon.communicate(timeout=5)
            self.assertEqual(daemon.returncode, 0, stderr)
        finally:
            stream.close()
            parent.close()
            if daemon.poll() is None:
                daemon.kill()
                daemon.communicate()

    def test_an_update_batch_is_reviewed_once_as_a_list(self):
        # "Update all" at once: every package arrives and is checked first,
        # then one review lists them; Install approves exactly that list.
        (self.root / "state/manager").mkdir(mode=0o700)
        (self.state / "upload").unlink()
        parent, child = socket.socketpair()
        try:
            parent.sendall(b"x")
            child.recv(1)
        except PermissionError:
            parent.close()
            child.close()
            self.skipTest("sandbox blocks local socket traffic")
        parent.settimeout(5)
        daemon = subprocess.Popen([DAEMON, "--control-fd", str(child.fileno()), "--root", self.root],
                                  pass_fds=(child.fileno(),), stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        child.close()
        stream = parent.makefile("rb")

        def command(line):
            parent.sendall(line.encode() + b"\n")
            return stream.readline().decode().rstrip("\n")

        phone = SoftwarePhone(self.tmp.name)
        host = None

        def announce(count):
            return phone.request(host, "POST", "/v1/companion/event", b"manager\tupdate-batch\t" + count + b"\n")

        def send(app, sequence):
            return phone.request(host, "POST", "/v1/upload", self.package_for(app, sequence))

        def phone_status():
            deadline = time.monotonic() + 10
            while True:
                reply = phone.request(host, "GET", "/v1/status")[1].decode()
                if not reply.startswith("STATUS\twaiting") or time.monotonic() > deadline:
                    return reply.rstrip("\n").split("\t")
                time.sleep(0.02)

        try:
            self.assertEqual(command("HELLO 1"), "HELLO\t1")
            host = command("SESSION lo 0").split("\t")[1]
            phone.pair(command, host)
            self.assertEqual(command("CANCEL"), "OK")
            host = command("SESSION lo 0").split("\t")[1]
            for bad in (b"0", b"17", b"02", b"x", b""):
                self.assertEqual(announce(bad)[0], 400, bad)
            self.assertEqual(announce(b"3"), (200, b"OK\n"))
            # Each is checked as it arrives and kept: no review yet.
            self.assertEqual(send("test", 2)[0], 202)
            self.assertEqual(phone_status()[1], "staged")
            fields = settled(command)
            self.assertEqual(fields[1:3] + fields[7:],
                             ["1", "-", "Package checked", "-", "perm:0:0", "recv:1:3"])
            self.assertTrue((self.state / "upload").exists())
            # A new application and the same one twice are left out.
            self.assertEqual(send("other", 2)[0], 400)
            self.assertEqual(phone_status()[1], "failed")
            self.assertEqual(send("test", 3)[0], 400)
            # The last arrived: one review for the list.
            fields = settled(command, ("1", "6"))
            self.assertEqual(fields[0:6] + fields[7:], ["STATUS", "2", "-", "-", "-", "0",
                                                        "Package verified; approve in iDrive", "-",
                                                        "perm:0:0", "batch:1"])
            self.assertEqual(phone_status()[1], "verified")
            listed = command("BATCH").split("\t")
            self.assertEqual(listed[0:3], ["BATCH", "3", "test|v1|v2|0|-|kept"])
            self.assertTrue(listed[3].startswith("other|-|-|0|-|left:"), listed)
            self.assertEqual(listed[4], "test|-|-|0|-|left:sent twice")
            # Its approval is the list's digest, never one package's.
            self.assertEqual(command("APPROVE " + "00" * 32 + " normal"), "ERR install")
            self.assertEqual(command("APPROVE " + fields[6] + " normal"), "OK installing")
            # (An ARM fixture on this host: the candidate cannot start and the
            # previous version comes back.)
            fields = settled(command, ("3",), timeout=20)
            self.assertEqual(fields[1], "5", fields)
            self.assertEqual(fields[10], "batch:1:0")
            self.assertEqual(fields[7], "Not installed: test, other")
            self.assertEqual(phone_status()[1], "failed")
            self.assertEqual(command("BATCH").split("\t")[2], "test|v1|v2|0|-|failed")
            # A batch left at its review ends, and what it kept goes.
            host = command("SESSION lo 0").split("\t")[1]
            self.assertEqual(announce(b"1"), (200, b"OK\n"))
            self.assertEqual(send("test", 4)[0], 202)
            fields = settled(command, ("1", "6"))
            self.assertEqual((fields[1], fields[10]), ("2", "batch:1"))
            self.assertTrue((self.state / "upload").exists())
            self.assertEqual(command("CANCEL"), "OK")
            self.assertFalse((self.state / "upload").exists())
            self.assertEqual(command("BATCH"), "BATCH\t0")
            self.assertEqual(command("QUIT"), "OK")
            _, stderr = daemon.communicate(timeout=5)
            self.assertEqual(daemon.returncode, 0, stderr)
        finally:
            stream.close()
            parent.close()
            if daemon.poll() is None:
                daemon.kill()
                daemon.communicate()

    def test_private_client_spawns_and_controls_daemon(self):
        (self.root / "state/manager").mkdir(mode=0o700)
        left, right = socket.socketpair()
        try:
            left.sendall(b"x")
            right.recv(1)
        except PermissionError:
            self.skipTest("sandbox blocks local socket traffic")
        finally:
            left.close()
            right.close()
        result = run(CLIENT, DAEMON, self.root)
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_gui_keeps_its_heartbeat_while_the_worker_is_slow(self):
        # dev62 in the car: Pair a phone closed the manager. The worker took
        # several seconds to prepare Wi-Fi Direct for SESSION, the GUI waited
        # without beating, and the launcher stops a GUI silent for 3 s. The
        # request now runs on the GUI's worker-channel thread.
        result = run(CLIENT, "keepalive")
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_a_unit_that_stood_still_is_not_a_silent_worker(self):
        # Simulator, NBT EVO (0.57.1): the unit stood still for 10 s with the
        # menu open. The GUI ran first afterwards, found its RUNNING request
        # older than its time limit and gave up on a worker that had not run
        # either: the menu was closed, reported as a crash and started hidden.
        result = run(CLIENT, "stall")
        self.assertEqual(result.returncode, 0, result.stderr)
        # A worker that runs and says nothing is given up on time, as before.
        result = run(CLIENT, "silent")
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_the_channel_names_the_request_that_closed_it_and_why(self):
        # crash-intake #36: a car's crash report said only that the worker was lost.
        result = run(CLIENT, "failures")
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_a_request_behind_a_slow_check_has_its_own_time(self):
        # The limit counts from when the worker gets the request, not from the button.
        result = run(CLIENT, "behind")
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_idle_list_error_keeps_a_ready_worker_alive(self):
        result = run(CLIENT, "list-error")
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_worker_channel_stops_promptly_while_busy(self):
        left, right = socket.socketpair()
        try:
            left.sendall(b"x")
            right.recv(1)
        except PermissionError:
            self.skipTest("sandbox blocks local socket traffic")
        finally:
            left.close()
            right.close()
        result = run(CLIENT, "stop")
        self.assertEqual(result.returncode, 0, result.stderr.decode())


if __name__ == "__main__":
    unittest.main()
