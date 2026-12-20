# SPDX-License-Identifier: MPL-2.0
"""Pairing a phone from the installer (launcher --pair-phone, --pair-phone-answer) on the
original NBT's profile: the host worker, iDrive's WLAN access point read through a fake
uaputl, a software phone on the address the session prints."""
import hashlib
import os
from pathlib import Path
import queue
import signal
import subprocess
import tempfile
import threading
import unittest
from phone_client import SoftwarePhone


ROOT = Path(__file__).resolve().parents[1]
BUILD = Path(os.environ.get("NBT_BUILD_DIR", ROOT / "build"))
LAUNCHER = BUILD / "launcher-host"
WORKER = BUILD / "managerd-test"
PASS = "k3;Z:9,x\\Q"


class PairPhoneTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        work = Path(self.tmp.name)
        self.root = work / "managed"
        for part in ("state/manager", "trust", "manager"):
            (self.root / part).mkdir(parents=True, mode=0o700, exist_ok=True)
        for path in [self.root, *self.root.rglob("*")]:
            path.chmod(0o700)
        self.debug = self.root / "manager/debug.log"
        self.debug.write_bytes(b"")
        self.debug.chmod(0o600)
        tool = work / "uaputl"
        tool.write_text(
            "#!/bin/sh\n"
            "[ \"$1\" = sys_cfg_ssid ] && printf 'SSID = BMW 12345\\n' && exit 0\n"
            f"[ \"$1\" = sys_cfg_wpa_passphrase ] && printf 'WPA passphrase = %s\\n' '{PASS}' && exit 0\n"
            "exit 2\n")
        tool.chmod(0o700)
        self.answer = work / "answer"
        self.env = dict(os.environ, NBT_TEST_PLATFORM="qnx6.5-x86", NBT_TEST_AP_TOOL=str(tool),
                        NBT_TEST_AP_IFACE="lo", NBT_TEST_PAIR_IFACE="lo",
                        NBT_TEST_PAIR_WORKER=str(WORKER), NBT_TEST_MANAGER_ROOT=str(self.root),
                        NBT_TEST_PAIR_ANSWER=str(self.answer), NBT_TEST_WFD_LIVE=str(work / "live"),
                        NBT_TEST_CONN_ROOT=str(work / "car"))
        self.phone = SoftwarePhone(self.tmp.name)

    def start(self, *args, **env):
        process = subprocess.Popen([str(LAUNCHER), "--pair-phone", *args], env=dict(self.env, **env),
                                   stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        lines = queue.Queue()

        def read():
            for line in process.stdout:
                lines.put(line.rstrip("\n"))
            lines.put(None)
        threading.Thread(target=read, daemon=True).start()

        def close():
            if process.poll() is None:
                process.kill()
            process.wait(timeout=10)
            process.stdout.close()
            process.stderr.close()
        self.addCleanup(close)
        return process, lines

    def expect(self, lines, prefix, timeout=15, skip=False):
        """The next line but WAITING ones (`skip`: any other) starts with `prefix`."""
        while True:
            line = lines.get(timeout=timeout)
            self.assertIsNotNone(line, f"ended before {prefix}")
            if (line.startswith("WAITING ") and not prefix.startswith("WAITING")) or (
                    skip and not line.startswith(prefix)):
                continue
            self.assertTrue(line.startswith(prefix), (prefix, line))
            return line

    def answer_with(self, *args):
        run = subprocess.run([str(LAUNCHER), "--pair-phone-answer", *args], env=self.env,
                             capture_output=True, text=True, timeout=10)
        return run.returncode, run.stdout

    def session(self):
        process, lines = self.start("wifi", "--timeout", "30")
        self.assertEqual(self.expect(lines, "PAIR_PHONE"), "PAIR_PHONE 1 method=wifi timeout=30")
        host = self.expect(lines, "LISTENING ").split()[1]
        qr = self.expect(lines, "QR ")
        self.assertTrue(qr.startswith("QR WIFI:T:WPA;S:BMW 12345;P:"), qr)
        self.assertEqual(self.expect(lines, "WAITING"), "WAITING 30")
        status, data = self.phone.pair_request(host)
        self.assertEqual(status, 202, data)
        digest = hashlib.sha256(bytes.fromhex(self.phone.last_nonce) + self.phone.public).digest()
        code = f"{int.from_bytes(digest[:4], 'big') % 1000000:06d}"
        _, action, shown, name = self.expect(lines, "PROPOSAL ").split(" ", 3)
        self.assertEqual((shown, name), (code, self.phone.name))
        return process, lines, action

    def test_paired_with_the_installer_answering(self):
        process, lines, action = self.session()
        self.assertEqual(self.answer_with(action, "yes"), (0, "ANSWERED\n"))
        self.assertEqual(self.expect(lines, "RESULT "), "RESULT PAIRED Test phone")
        self.assertEqual(process.wait(timeout=10), 0)
        self.assertEqual(len(list((self.root / "trust/phones").glob("*.conf"))), 1)
        self.assertFalse(self.answer.exists())
        log = self.debug.read_text()
        self.assertIn("car Wi-Fi ready on lo", log)
        self.assertNotIn(PASS, log)

    def test_refused_by_the_installer(self):
        process, lines, action = self.session()
        self.assertEqual(self.answer_with("0" * 32, "yes"), (0, "ANSWERED\n"))  # another proposal's
        self.assertEqual(self.answer_with(action, "no"), (0, "ANSWERED\n"))
        self.assertEqual(self.expect(lines, "RESULT "), "RESULT REFUSED cancelled")
        self.assertEqual(process.wait(timeout=10), 1)
        self.assertEqual(list((self.root / "trust").glob("phones/*.conf")), [])

    def test_stopped_and_timed_out(self):
        process, lines = self.start("wifi")
        for prefix in ("PAIR_PHONE", "LISTENING", "QR", "WAITING 120"):
            self.expect(lines, prefix)
        process.send_signal(signal.SIGTERM)
        self.assertEqual(self.expect(lines, "RESULT "), "RESULT STOPPED")
        self.assertEqual(process.wait(timeout=10), 1)
        process, lines = self.start("wifi", "--timeout", "1")
        self.assertEqual(self.expect(lines, "RESULT ", timeout=20, skip=True), "RESULT TIMEOUT")
        self.assertEqual(process.wait(timeout=10), 1)

    def test_usb_waits_for_a_phone(self):
        process, lines = self.start("usb", "--timeout", "30")
        self.assertEqual(self.expect(lines, "PAIR_PHONE"), "PAIR_PHONE 1 method=usb timeout=30")
        self.assertEqual(self.expect(lines, "WAITING"), "WAITING 30")
        self.assertEqual(self.expect(lines, "USB "), "USB connect")
        process.send_signal(signal.SIGTERM)
        self.assertEqual(self.expect(lines, "RESULT "), "RESULT STOPPED")
        self.assertEqual(process.wait(timeout=10), 1)

    def test_access_point_down(self):
        process, lines = self.start("wifi", NBT_TEST_AP_IFACE="nbtdown0",
                                    NBT_TEST_PAIR_IFACE="nbtdown0")
        self.expect(lines, "PAIR_PHONE")
        self.assertEqual(self.expect(lines, "RESULT "), "RESULT UNAVAILABLE network-unavailable")
        self.assertEqual(process.wait(timeout=10), 2)

    def test_usage(self):
        for args in (["bluetooth"], [], ["wifi", "--timeout", "0"], ["wifi", "--timeout", "601"],
                     ["usb", "--timeout"], ["wifi", "--wait", "5"]):
            with self.subTest(args=args):
                run = subprocess.run([str(LAUNCHER), "--pair-phone", *args], env=self.env,
                                     capture_output=True, text=True, timeout=10)
                self.assertEqual((run.returncode, run.stdout), (64, "RESULT USAGE\n"))
        for args in (["ABCD", "yes"], ["0" * 33, "no"], ["", "yes"], ["ab", "maybe"], ["ab"]):
            with self.subTest(args=args):
                self.assertEqual(self.answer_with(*args), (64, "RESULT USAGE\n"))
        self.assertFalse(self.answer.exists())


if __name__ == "__main__":
    unittest.main()
