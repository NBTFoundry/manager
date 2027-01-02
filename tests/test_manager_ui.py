# SPDX-License-Identifier: MPL-2.0
from phone_client import SoftwarePhone
import scratch
from test_app_host import app_holder
import fcntl
import hashlib
import os
import shutil
import signal
import struct
import time
from pathlib import Path
import socket
import subprocess
import tempfile
import unittest
from unittest import mock


ROOT = Path(__file__).resolve().parents[1]
BUILD = Path(os.environ.get("NBT_BUILD_DIR", ROOT / "build"))
PROBE = BUILD / "ui-probe"
DAEMON = BUILD / "managerd-test"
PACK = ROOT / "tools/package.py"
LOADING, APPS, SETTINGS, PAIRING, REVIEW, PROGRESS, RESULT, ERROR, CHOICE, UNINSTALL, WAITING, PHONE_CONFIRM = range(12)
RESTART, STATUS, GAMEPAD_TEST, TOOLS, SSH_CONFIRM, RESTARTING = 14, 15, 16, 21, 22, 27
SECTIONS, SHORTCUTS, SHORTCUT_PICK = 28, 29, 30
SECTION_NAMES = ["Display", "Controller", "Sound", "Pairing", "App shortcuts", "Maintenance"]
TEST_APP = BUILD / "test-app-host"


def run(*args):
    return subprocess.run([str(a) for a in args], stdout=subprocess.PIPE,
                          stderr=subprocess.PIPE, check=False)


def elf(content):
    out = bytearray(128)
    out[:7] = b"\x7fELF\x01\x01\x01"
    out[16:20] = b"\x02\x00\x28\x00"
    out[52:52 + len(content)] = content
    return bytes(out)


class View:
    def __init__(self, line):
        fields = line.rstrip("\n").split("\t")
        if len(fields) != 16 or fields[0] != "VIEW":
            raise AssertionError("unexpected probe output: " + line)
        self.screen, self.busy, self.focus, self.exit = (int(x) for x in fields[1:5])
        self.title = fields[5]
        self.lines = fields[6].split("|") if fields[6] else []
        self.install_name = fields[14] if len(fields) > 14 else ""
        self.install_version = fields[15] if len(fields) > 15 else ""
        self.items = fields[7].split("|") if fields[7] else []
        # The dialog over the view, if any.
        self.modal_title, self.modal_text = fields[8], fields[9]
        self.modal_progress = int(fields[10])
        self.modal_items = fields[11].split("|") if fields[11] else []
        self.modal_focus = int(fields[12])

    def text(self):
        return "\n".join([self.title, self.install_name, self.install_version, *self.lines, *self.items])


class ManagerUiTests(unittest.TestCase):
    """Drives the GUI controller against the real worker over its private channel."""

    @classmethod
    def setUpClass(cls):
        cls.keys = tempfile.TemporaryDirectory()
        cls.key = Path(cls.keys.name) / "key.pem"
        cls.public = Path(cls.keys.name) / "public.pem"
        for args in (("openssl", "genpkey", "-algorithm", "RSA", "-pkeyopt",
                      "rsa_keygen_bits:3072", "-out", cls.key),
                     ("openssl", "pkey", "-in", cls.key, "-pubout", "-out", cls.public)):
            result = run(*args)
            if result.returncode:
                raise RuntimeError(result.stderr.decode())

    @classmethod
    def tearDownClass(cls):
        cls.keys.cleanup()

    def setUp(self):
        self.enterContext(mock.patch.dict(os.environ, {"NBT_TEST_APPS_KEY": str(self.public)}))
        try:
            left, right = socket.socketpair()
            left.sendall(b"x")
            right.recv(1)
            left.close()
            right.close()
        except PermissionError:
            self.skipTest("sandbox blocks local socket traffic")
        self.tmp = scratch.Folder()
        self.root = Path(self.tmp.name) / "managed"
        for part in ("data/test", "apps/test/bin", "state/test", "state/manager", "trust/apps", "trust/keys", "manager"):
            (self.root / part).mkdir(parents=True, exist_ok=True, mode=0o700)
        for path in [self.root, *self.root.rglob("*")]:
            if path.is_dir():
                path.chmod(0o700)
        self.active = self.root / "apps/test/bin/app"
        self.old = elf(b"old version")
        self.active.write_bytes(self.old)
        self.active.chmod(0o700)
        record = ("NBTSTATE1\nsequence=00000000000000000001\n"
                  "highwater=00000000000000000001\nversion=v1\n"
                  f"sha256={hashlib.sha256(self.old).hexdigest()}\n")
        self.private(self.root / "state/test/installed", record.encode())
        self.private(self.root / "trust/apps/test.conf", b"NBTAPP1\ncompat=demo-1\n")
        source = Path(self.tmp.name) / "source"
        source.write_bytes(elf(b"new version"))
        package = Path(self.tmp.name) / "package"
        result = run("python3", PACK, "--app", "test", "--version", "v2", "--sequence", 2,
                     "--compat", "demo-1", "--key", self.key, "--output", package, source)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.package = package.read_bytes()
        self.phone = SoftwarePhone(self.tmp.name)
        conn = Path(self.tmp.name) / "car"
        (conn / "var/opt/conn/carplay").mkdir(parents=True)
        secret = b"development-only"
        mask = b"NBTEvo0715"
        (conn / "var/opt/conn/WFDPass.conf").write_text(bytes(c ^ mask[i % len(mask)] for i,c in enumerate(secret)).hex())
        (conn / "var/opt/conn/carplay/iap2_Wifi.cfg").write_text("SSID=BMW Test CarPlay\n")
        self.enterContext(mock.patch.dict(os.environ, {"NBT_TEST_CONN_ROOT": str(conn)}))
        # The car's CarPlay configuration, where its make is read (absent: none reported).
        self.car_make = conn / "var/opt/conn/carplay/carplay.ini"
        self.enterContext(mock.patch.dict(os.environ, {"NBT_TEST_CAR_MAKE": str(self.car_make)}))
        # The worker's system tools (restart the head unit, enable SSH) only
        # record their call; the tools path never touches the car.
        self.system_log = Path(self.tmp.name) / "system.log"
        self.enterContext(mock.patch.dict(os.environ,
                                          {"NBT_TEST_SYSTEM_LOG": str(self.system_log)}))
        self.probe = subprocess.Popen([PROBE, DAEMON, self.root], stdin=subprocess.PIPE,
                                      stdout=subprocess.PIPE, text=True)
        self.initial = self.view()

    def tearDown(self):
        if hasattr(self, "probe"):
            if self.probe.poll() is None:
                self.probe.kill()
            self.probe.communicate()
        if hasattr(self, "tmp"):
            self.tmp.cleanup()

    @staticmethod
    def private(path, data):
        path.write_bytes(data)
        path.chmod(0o600)

    def view(self):
        return View(self.probe.stdout.readline())

    def send(self, *commands):
        for command in commands:
            self.probe.stdin.write(command + "\n")
            self.probe.stdin.flush()
            if command in ("link", "address"):
                line = self.probe.stdout.readline()
                if command == "link":
                    self.assertTrue(line.startswith("LINK\t"), line)
                    self.link = line.rstrip("\n")[5:]
                else:
                    self.assertTrue(line.startswith("ADDRESS\t"), line)
                    self.host = line.rstrip("\n")[8:]
            view = self.view()
        return view

    def finish(self):
        self.probe.stdin.close()
        self.assertEqual(self.probe.wait(timeout=10), 0)

    def until(self, screen):
        for _ in range(8):
            view = self.send("poll")
            if view.screen == screen:
                return view
        self.fail(f"Expected screen {screen}: {view.text()}")

    def open_wifi_pairing(self):
        # Settings > Pairing > Add phone > Wi-Fi.
        view = self.send("down", "down", "down", "select")
        self.assertEqual((view.screen, view.items), (SECTIONS, SECTION_NAMES), view.text())
        view = self.send("down", "down", "down", "select")
        self.assertEqual((view.screen, view.title, view.items),
                         (SETTINGS, "Pairing",
                          ["Open from phone", "Connection", "Add phone", "Paired phones"]))
        view = self.send("down", "down", "select")
        self.assertEqual(view.items, ["USB", "Wi-Fi", "Release USB"])
        view = self.send("down", "select", "address", "link")
        self.assertEqual(view.screen, PAIRING, view.text())
        self.assertTrue(self.link.startswith("WIFI:T:WPA;"))
        self.assertNotIn("http", self.link)

    def pair_phone(self):
        self.open_wifi_pairing()
        self.assertEqual(self.phone.pair_request(self.host)[0], 202)
        view = self.until(PHONE_CONFIRM)
        self.assertEqual(view.focus, 0)
        self.assertEqual(view.items, ["No", "Yes, pair"])
        view = self.send("down", "select")
        self.assertEqual(view.screen, RESULT, view.text())
        self.assertIn("Phone paired", view.lines)
        status, data = self.phone.request(self.host, "GET", "/v1/status")
        self.assertEqual(status, 200)
        self.assertIn(b"STATUS\tpaired\tPhone paired\nCAR\t02:11:22:33:44:55\t", data)
        self.send("select")

    def upload_review(self, package=None):
        self.assertEqual(self.phone.request(self.host, "POST", "/v1/upload", package or self.package)[0], 202)
        view = self.until(REVIEW)
        self.assertEqual(view.focus, 0)
        self.assertEqual(view.items[0], "Cancel")
        return view

    def test_a_package_is_named_while_it_arrives(self):
        # Its manifest is at the start of the file: the install screen names
        # the application, with the version installed, before the rest is in.
        self.pair_phone()
        finish = self.phone.begin_upload(self.host, self.package, 400)
        view = self.until(PROGRESS)
        for _ in range(8):
            if view.install_name:
                break
            view = self.send("poll")
        self.assertEqual((view.title, view.install_name, view.install_version),
                         ("Installing", "test", "v1 \u2013 v2"), view.text())
        self.assertEqual(finish(), 202)
        view = self.until(REVIEW)
        self.assertEqual((view.install_name, view.install_version), ("test", "v1 \u2013 v2"))
        self.finish()

    def test_signed_upload_approval_failure_and_rollback_are_visible(self):
        self.pair_phone()
        view = self.upload_review()
        self.assertEqual(view.install_version, "v1 \u2013 v2")
        view = self.send("up", "select")  # Install: the one confirmation
        if view.screen != RESULT:
            view = self.until(RESULT)
        self.assertIn("Update failed", view.lines)
        self.assertEqual(self.active.read_bytes(), self.old)
        status, data = self.phone.request(self.host, "GET", "/v1/status")
        self.assertEqual(status, 200)
        self.assertIn(b"\tfailed\tUpdate failed; previous application restored", data)
        self.finish()

    def test_rejection_and_remote_uninstall_need_the_car(self):
        self.pair_phone()
        self.upload_review()
        view = self.send("select")
        self.assertEqual(view.screen, APPS)
        self.assertIn(b"\tcancelled\t", self.phone.request(self.host, "GET", "/v1/status")[1])
        self.assertEqual(self.phone.request(self.host, "POST", "/v1/remove", b"test\n")[0], 202)
        view = self.until(UNINSTALL)
        self.assertEqual(view.focus, 0)
        self.assertIn("Requested by Test phone", view.lines)
        self.assertTrue(self.active.exists())
        self.send("select")
        self.assertIn(b"\tcancelled\t", self.phone.request(self.host, "GET", "/v1/status")[1])
        self.send("select")
        self.assertEqual(self.phone.request(self.host, "POST", "/v1/remove", b"test\n")[0], 202)
        self.until(UNINSTALL)
        view = self.send("down", "select")
        self.assertIn("Application uninstalled", view.lines)
        self.assertFalse(self.active.exists())
        self.assertIn(b"\tremoved\t", self.phone.request(self.host, "GET", "/v1/status")[1])
        self.finish()

    def test_first_install_and_settings_apply_without_another_car_prompt(self):
        self.pair_phone()
        source = Path(self.tmp.name) / "other.elf"
        source.write_bytes(elf(b"new application"))
        package = Path(self.tmp.name) / "other.nbt"
        result = run("python3", PACK, "--app", "other", "--version", "v1", "--sequence", 1,
                     "--compat", "demo-1", "--key", self.key, "--output", package,
                     "--setting", "background|Background|blue|blue,red", source)
        self.assertEqual(result.returncode, 0, result.stderr)
        view = self.upload_review(package.read_bytes())
        self.assertEqual(view.items, ["Cancel", "Install"])
        view = self.send("up", "select")
        if view.screen != RESULT:
            view = self.until(RESULT)
        self.assertEqual(view.title, "Application installed")
        self.assertEqual(self.phone.request(self.host, "POST", "/v1/settings/read", b"other\n"),
                         (200, b"SETTINGS\t1\nbackground|Background|blue|blue,red\n"))
        self.assertEqual(self.phone.request(self.host, "POST", "/v1/settings/set", b"other\tbackground\tred\n"),
                         (200, b"OK\n"))
        self.assertIn(b"background|Background|red|", self.phone.request(self.host, "POST", "/v1/settings/read", b"other\n")[1])
        self.assertEqual(self.phone.request(self.host, "POST", "/v1/settings/set", b"other\tbackground\tinvalid\n")[0], 409)
        # Start with the car, from the paired phone (PROTOCOL.md, "Autostart").
        autostart = lambda body: self.phone.request(self.host, "POST", "/v1/autostart", body)
        self.assertEqual(autostart(b"other\n"), (200, b"AUTOSTART\toff\tready\n"))
        self.assertEqual(autostart(b"other\ton\n"), (200, b"OK\n"))
        self.assertEqual(autostart(b"other\n"), (200, b"AUTOSTART\ton\tready\n"))
        for bad in (b"other\tyes\n", b"manager\ton\n", b"missing\n", b"other", b""):
            self.assertEqual(autostart(bad)[0], 400, bad)
        self.assertEqual(self.send("poll").screen, RESULT)
        self.finish()

    def developer_key(self, name):
        key = Path(self.tmp.name) / (name + ".pem")
        self.assertEqual(run("openssl", "genpkey", "-algorithm", "RSA", "-pkeyopt",
                             "rsa_keygen_bits:3072", "-out", key).returncode, 0)
        der = run("openssl", "pkey", "-in", key, "-pubout", "-outform", "DER").stdout
        return key, der, hashlib.sha256(der).hexdigest()

    def signed(self, key, app, version, sequence, content, extra=()):
        tag = content + bytes(str(key) + " ".join(extra), "utf-8")
        name = f"{app}-{version}-{hashlib.sha256(tag).hexdigest()[:8]}"
        source = Path(self.tmp.name) / f"{name}.elf"
        source.write_bytes(elf(content))
        package = Path(self.tmp.name) / f"{name}.nbt"
        result = run("python3", PACK, "--app", app, "--version", version, "--sequence", sequence,
                     "--compat", "demo-1", "--key", key, "--output", package, *extra, source)
        self.assertEqual(result.returncode, 0, result.stderr)
        return package.read_bytes()

    def test_review_lists_the_permissions_of_a_new_app(self):
        """docs/permissions.md: what a new application uses, then what it can do
        to the car, from its signed declaration."""
        self.pair_phone()
        bridge = lambda *args: ["--bridge", "1.9", *args]
        cases = (
            (bridge("--bridge-optional", "diag", "--bridge-diag", "12:read+codes+clear,29:read"),
             ["Uses: engine data", "Can: clear fault codes (when parked)"]),
            (bridge("--bridge-optional", "diag", "--bridge-diag", "12:read+codes"), ["Uses: engine data"]),
            (bridge("--bridge-optional", "diag,most,service", "--bridge-uses", "show",
                    "--bridge-diag", "12:read+control+drive", "--bridge-most", "rx:*.*.*,tx:*.*.*"),
             ["Uses: background, engine data, MOST bus",
              "Can: control the car, send any car command (even while driving)"]),
        )
        # Rejecting a new application leaves nothing that blocks the next upload.
        for i, (args, lines) in enumerate(cases):
            view = self.upload_review(self.signed(self.key, "permapp", "v1", 1, str(i).encode(), args))
            text = " ".join(view.lines)  # a long line wraps onto the next
            for line in lines:
                self.assertIn(line, text)
            self.assertEqual(text.count("Can:"), sum(line.startswith("Can:") for line in lines), text)
            self.assertFalse(any(line.startswith("Developer key") for line in view.lines))
            self.assertEqual(self.send("select").screen, APPS)  # Reject
        self.finish()

    def test_theme_is_the_setting_or_the_cars_make(self):
        self.pair_phone()
        theme = lambda: self.phone.request(self.host, "GET", "/v1/theme")
        # Automatic, and a car that reports no make: BMW.
        self.assertEqual(theme(), (200, b"THEME\tbmw\n"))
        # A MINI keeps BMW as its manufacturer; its logo says MINI.
        self.car_make.write_text("[General]\nManufacturer=BMW\nOEMIconLabel=MINI\n")
        self.assertEqual(theme(), (200, b"THEME\tmini\n"))
        self.car_make.write_text("[General]\r\nManufacturer=Toyota\r\n[Screen]\r\nWidth=1280\r\n")
        self.assertEqual(theme(), (200, b"THEME\tsupra\n"))
        # A theme chosen on the car wins over the make; Automatic gives it back.
        self.private(self.root / "manager/theme", b"bmw\n")
        self.assertEqual(theme(), (200, b"THEME\tbmw\n"))
        self.private(self.root / "manager/theme", b"auto\n")
        self.assertEqual(theme(), (200, b"THEME\tsupra\n"))
        # The phone reads it; the manager's settings are changed on the car only.
        self.assertEqual(self.phone.request(self.host, "POST", "/v1/settings/set",
                                            b"manager\ttheme\tmini\n")[0], 400)
        self.assertEqual(self.phone.request(self.host, "POST", "/v1/theme", b"")[0], 400)
        self.finish()

    def test_theme_chosen_in_settings(self):
        view = self.send("down", "down", "down", "select", "select")  # Settings > Display
        self.assertEqual((view.title, view.items), ("Display", ["Theme", "Animations", "HUD / KOMBI", "6WA", "Language"]))
        view = self.send("select")
        self.assertEqual((view.screen, view.title), (CHOICE, "Theme"), view.text())
        self.assertEqual(view.items, ["Automatic", "BMW", "MINI", "Supra"])
        view = self.send("down", "down", "select")
        self.assertEqual(view.screen, SETTINGS, view.text())
        self.assertEqual(view.items[0], "Theme")
        self.assertEqual((self.root / "manager/theme").read_text(), "mini\n")
        view = self.send("down", "select")  # Animations
        self.assertEqual((view.title, view.items), ("Animations", ["off", "on"]))
        view = self.send("up", "select")
        self.assertEqual(view.items[1], "Animations")
        self.assertEqual((self.root / "manager/motion").read_text(), "off\n")
        view = self.send("down", "select")
        self.assertEqual(view.items, ["off", "6WA", "6WB", "6WB NBT", "J29 (Supra)",
                                      "G30 (G-series)"])
        self.send("down", "select")
        self.assertEqual((self.root / "manager/hud").read_text(), "6wa\n")
        view = self.send("down", "select")
        self.assertEqual(view.items, ["F20", "F15", "F30"])
        self.send("down", "select")
        self.assertEqual((self.root / "manager/hud-layout").read_text(), "f15\n")
        self.finish()

    def key_request(self, path, body):
        return self.phone.request(self.host, "POST", path, body)

    def test_developer_keys_install_update_and_removal(self):
        self.pair_phone()
        key, der, key_id = self.developer_key("alice")
        add = f"NBTKEY1\nname=Alice\nkey={der.hex()}\n".encode()
        # Malformed or weak keys never reach the car's screen.
        weak = run("openssl", "genpkey", "-algorithm", "RSA", "-pkeyopt", "rsa_keygen_bits:2048",
                   "-out", Path(self.tmp.name) / "weak.pem")
        self.assertEqual(weak.returncode, 0)
        weak_der = run("openssl", "pkey", "-in", Path(self.tmp.name) / "weak.pem", "-pubout",
                       "-outform", "DER").stdout
        for bad in (f"NBTKEY1\nname=Weak\nkey={weak_der.hex()}\n".encode(),
                    f"NBTKEY1\nname=Alice\nkey={der.hex().upper()}\n".encode(),
                    f"NBTKEY1\nname=\nkey={der.hex()}\n".encode(),
                    f"NBTKEY1\nname=Alice\nkey={der.hex()[:-2]}\n".encode(), b"NBTKEY1\n"):
            self.assertEqual(self.key_request("/v1/keys/add", bad)[0], 400, bad[:40])
        self.assertEqual(self.phone.request(self.host, "GET", "/v1/keys"), (200, b"KEYS\t0\n"))
        # Added only once the driver says yes, with the fingerprint the phone shows.
        self.assertEqual(self.key_request("/v1/keys/add", add),
                         (202, b"STATUS\twaiting\tConfirm the key on the car\n"))
        view = self.until(PHONE_CONFIRM)
        self.assertEqual((view.title, view.focus, view.items),
                         ("Add developer key Alice?", 0, ["No", "Yes, add key"]))
        fingerprint = " ".join(key_id[i:i + 4] for i in range(0, 16, 4))
        self.assertEqual(view.lines, ["Requested by Test phone", "Fingerprint: " + fingerprint,
                                      "Its apps can do everything NBTFoundry's apps can"])
        view = self.send("down", "select")
        self.assertIn("Developer key added", view.lines)
        self.assertIn(b"STATUS\tkey-added\tDeveloper key added", self.phone.request(self.host, "GET", "/v1/status")[1])
        self.send("select")
        status, data = self.phone.request(self.host, "GET", "/v1/keys")
        self.assertEqual(status, 200)
        self.assertRegex(data.decode(), f"^KEYS\t1\n{key_id}\tAlice\t[1-9][0-9]*\n$")
        self.assertEqual(self.key_request("/v1/keys/add", add)[0], 409)
        # A new application signed with it installs, and its review names the developer.
        view = self.upload_review(self.signed(key, "devapp", "v1", 1, b"developer app"))
        self.assertIn("Developer key: Alice", view.lines)
        view = self.send("up", "select")
        if view.screen != RESULT:
            view = self.until(RESULT)
        self.assertEqual(view.title, "Application installed")
        self.send("select")
        profile = (self.root / "trust/apps/devapp.conf").read_text()
        self.assertEqual(profile, f"NBTAPP1\ncompat=demo-1\nsigner={key_id}\n")
        # Each application stays with its signer: neither key updates the other's.
        for package in (self.signed(self.key, "devapp", "v2", 2, b"taken over"),
                        self.signed(key, "test", "v3", 3, b"taken over")):
            self.assertEqual(self.phone.request(self.host, "POST", "/v1/upload", package)[0], 202)
            for _ in range(8):
                status = self.phone.request(self.host, "GET", "/v1/status")[1]
                if b"\tfailed\t" in status:
                    break
                self.send("poll")
            self.assertIn(b"\tfailed\t", status)
            self.send("poll")
        # Removed: its application stays and runs, but nothing signed with it installs.
        self.assertEqual(self.key_request("/v1/keys/remove", key_id.encode() + b"\n"),
                         (202, b"STATUS\twaiting\tConfirm on the car\n"))
        view = self.until(PHONE_CONFIRM)
        self.assertEqual((view.title, view.items), ("Remove developer key Alice?",
                                                    ["No", "Yes, remove key"]))
        self.assertIn("Its apps stay installed but can no longer be updated", view.lines)
        view = self.send("down", "select")
        self.assertIn("Developer key removed", view.lines)
        self.send("select")
        self.assertEqual(self.phone.request(self.host, "GET", "/v1/keys"), (200, b"KEYS\t0\n"))
        self.assertEqual(self.key_request("/v1/keys/remove", key_id.encode() + b"\n")[0], 404)
        self.assertTrue((self.root / "trust/apps/devapp.conf").exists())
        self.assertEqual(self.phone.request(self.host, "POST", "/v1/upload",
                                            self.signed(key, "devapp", "v2", 2, b"update"))[0], 202)
        for _ in range(8):
            status = self.phone.request(self.host, "GET", "/v1/status")[1]
            if b"\tfailed\t" in status:
                break
            self.send("poll")
        self.assertIn(b"signing key removed from this car", status)
        self.finish()

    def test_pairing_qr_contains_only_wifi(self):
        try:
            import zxingcpp
            from PIL import Image
        except ImportError:
            self.skipTest("zxing-cpp or Pillow not installed")
        self.open_wifi_pairing()
        snapshot = Path(self.tmp.name) / "screen.pgm"
        self.send("snapshot " + str(snapshot))
        results = zxingcpp.read_barcodes(Image.open(snapshot))
        self.assertEqual([r.text for r in results], [self.link])
        self.assertTrue(self.link.startswith("WIFI:"))
        self.send("back")
        self.finish()

    def test_status_page_and_gamepad_test_render(self):
        # Settings > Status (its last item), then the gamepad test, each frame
        # drawn by the renderer; BACK returns to Status, then to Settings.
        view = self.send("down", "down", "down", "select")
        view = self.send(*(["down"] * 5), "select")  # Settings > Maintenance
        self.assertEqual(view.items, ["Debug log", "Status", "Self test", "Tools"])
        view = self.send("down", "select")
        self.assertEqual((view.screen, view.title), (STATUS, "Status"), view.text())
        self.assertEqual(view.items, ["Test the gamepad"])
        self.assertIn("Last error: none since the manager opened", view.lines)
        view = self.send("select")
        self.assertEqual((view.screen, view.title), (GAMEPAD_TEST, "Gamepad test"), view.text())
        self.assertEqual(view.items, [])
        view = self.send("back")
        self.assertEqual(view.screen, STATUS, view.text())
        view = self.send("back")
        self.assertEqual((view.screen, view.focus), (SETTINGS, 1), view.text())
        self.send("back", "back")
        self.finish()

    def test_tools_enable_ssh_and_restart(self):
        # Settings > Tools, after Status and Self test: enabling SSH, which the worker turns
        # into the head unit's OPT_DEBUG package (recorded by the host build), and restarting
        # the head unit (asked first, the existing IDRIVE RESTART): last, as its dialog takes
        # no input.
        view = self.send("down", "select")
        self.assertEqual((view.screen, view.items), (SECTIONS, SECTION_NAMES), view.text())
        view = self.send(*(["down"] * 5), "select")
        self.assertEqual((view.screen, view.title, view.items[-1]), (SETTINGS, "Maintenance", "Tools"))
        view = self.send("down", "down", "down", "select")
        self.assertEqual((view.screen, view.title, view.items),
                         (TOOLS, "Tools", ["Restart head unit", "Enable SSH"]))
        view = self.send("back")
        self.assertEqual((view.screen, view.focus), (SETTINGS, 3), view.text())
        view = self.send("select", "down", "select")
        self.assertEqual((view.screen, view.title, view.focus, view.items),
                         (SSH_CONFIRM, "Enable SSH?", 0, ["No", "Enable SSH"]))
        self.assertIn("SSH, Telnet and qconn open as root to the car's network", view.lines)
        self.assertIn("On until the head unit restarts", view.lines)
        view = self.send("select")  # No
        self.assertEqual((view.screen, view.focus), (TOOLS, 1), view.text())
        view = self.send("select")  # Enable SSH
        self.assertEqual(view.screen, SSH_CONFIRM)
        view = self.send("down", "select")  # Enable SSH
        if view.screen != RESULT:
            view = self.until(RESULT)
        self.assertEqual(view.title, "Tools")
        self.assertIn("SSH enabled", view.lines)
        self.assertIn("On until the head unit restarts", view.lines)
        # Back on the list, Settings focused, then Settings > Tools > Restart head unit?
        view = self.send("select")  # OK
        view = self.until(APPS)
        self.assertEqual(view.focus, 1)
        self.send("select")
        view = self.send(*(["down"] * 5), "select", "down", "down", "down", "select")
        self.assertEqual(view.screen, TOOLS)
        # Restart head unit asks first, Later focused; the answer sends IDRIVE RESTART.
        view = self.send("select")
        self.assertEqual((view.screen, view.title, view.focus, view.items),
                         (RESTART, "Restart head unit?", 0, ["Later", "Restart head unit"]))
        self.assertEqual(view.lines, ["The whole system restarts, as car off/on"])
        view = self.send("down", "select")
        if view.screen != RESTARTING:
            view = self.until(RESTARTING)
        self.assertEqual((view.modal_title, view.modal_text, view.modal_items),
                         ("Restarting the head unit", "The whole system restarts", []))
        # Nothing moves while the head unit goes down.
        view = self.send("back", "down", "select")
        self.assertEqual(view.screen, RESTARTING, view.text())
        self.assertEqual(self.system_log.read_text().splitlines()[-2:],
                         ["enable ssh", "restart idrive"])
        self.finish()

    def lock_holder(self, path):
        try:
            fd = os.open(path, os.O_RDONLY)
        except FileNotFoundError:
            return 0
        try:
            request = struct.pack("hhqqi", fcntl.F_WRLCK, os.SEEK_SET, 0, 0, 0) + b"\0" * 4
            kind, _, _, _, pid = struct.unpack("hhqqi", fcntl.fcntl(fd, fcntl.F_GETLK, request)[:28])
            return 0 if kind == fcntl.F_UNLCK else pid
        finally:
            os.close(fd)

    def test_running_worker_leaves_the_manager_lock_to_the_launcher(self):
        # The launcher confirms a manager trial while its worker runs; the
        # worker holding the manager transaction lock made that fail.
        self.assertFalse(self.lock_holder(self.root / "state/manager/lock"))

    def test_push_starts_and_settings_stop_an_application(self):
        # A host-runnable application this time.
        shutil.copyfile(TEST_APP, self.active)
        self.active.chmod(0o700)
        record = ("NBTSTATE1\nsequence=00000000000000000001\nhighwater=00000000000000000001\nversion=v1\n"
                  f"sha256={hashlib.sha256(self.active.read_bytes()).hexdigest()}\n")
        self.private(self.root / "state/test/installed", record.encode())
        host_lock = self.root / "state/test/host.lock"
        try:
            view = self.send("select")
            # The application starts without the screen (in the background):
            # the manager stays open and lists it running; nothing moves the list.
            self.assertEqual(view.exit, 0, view.text())
            self.assertEqual(view.lines, ["Push to start, hold to stop; OPTION for settings"])
            self.assertFalse(view.modal_title)
            deadline = time.monotonic() + 8
            while not app_holder(self.root / "state/test/lease") and time.monotonic() < deadline:
                time.sleep(0.05)
            self.assertTrue(self.lock_holder(host_lock))
            for _ in range(10):
                if view.items[0] == "test  (running)":
                    break
                view = self.send("poll")
            self.assertEqual(view.items[0], "test  (running)")
            self.assertEqual(view.exit, 0, view.text())
            self.finish()
            # Opening the manager again: the application is still running.
            self.probe = subprocess.Popen([PROBE, DAEMON, self.root], stdin=subprocess.PIPE,
                                          stdout=subprocess.PIPE, text=True)
            view = self.view()
            self.assertEqual(view.items[0], "test  (running)")
            view = self.send("select")
            self.assertEqual(view.exit, 0, view.text())
            self.assertEqual((view.modal_text, view.modal_items), ("test is already running", ["OK"]))
            view = self.send("select")  # OK
            self.assertFalse(view.modal_title)
            # OPTION opens its settings: Start with the car, App shortcut, then
            # stopping it.
            view = self.send("option")
            self.assertEqual((view.screen, view.title, view.items),
                             (SETTINGS, "test settings",
                              ["Start with the car", "Stop test", "Uninstall test"]))
            self.assertFalse(view.modal_title)
            view = self.send("select")
            for _ in range(10):
                if (self.root / "state/test/autostart").exists():
                    break
                view = self.send("poll")
            self.assertEqual(view.items[0], "Start with the car")
            self.assertEqual((self.root / "state/test/autostart").read_text(),
                             "NBTAUTO1\nenabled=1\n")
            view = self.send("down", "select")
            self.assertEqual(view.screen, SETTINGS)
            for _ in range(10):
                if view.items == ["Start with the car", "Uninstall test"]:
                    break
                view = self.send("poll")
            self.assertEqual(view.items, ["Start with the car", "Uninstall test"])
            self.assertFalse(self.lock_holder(host_lock))
            # Stopped, it can be uninstalled: asked first, then gone with its data.
            view = self.send("select")
            self.assertEqual((view.title, view.items), ("Uninstall test?", ["No", "Yes, uninstall"]))
            view = self.send("down", "select")
            for _ in range(10):
                if view.screen == APPS and view.items[0] == "Settings":
                    break
                view = self.send("poll")
            self.assertEqual(view.items[0], "Settings")
            for path in ("apps/test", "state/test", "data/test", "trust/apps/test.conf"):
                self.assertFalse((self.root / path).exists(), path)
            self.finish()
        finally:
            pid = self.lock_holder(host_lock)
            if pid:
                os.kill(pid, signal.SIGKILL)


if __name__ == "__main__":
    unittest.main()
