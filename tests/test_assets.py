# SPDX-License-Identifier: MPL-2.0
"""Asset files in NBTMGR2 packages (PROTOCOL.md "Assets"), a .tar.zst after the
executable: the packer, the car's checks, and the files installed, swapped,
restored and removed with the executable."""
import hashlib
import io
import os
from pathlib import Path
import stat
import struct
import subprocess
import tarfile
import tempfile
import unittest
from unittest import mock


ROOT = Path(__file__).resolve().parents[1]
BUILD = Path(os.environ.get("NBT_BUILD_DIR", ROOT / "build"))
VERIFY = BUILD / "nbt-verify"
PROBE = BUILD / "transaction-probe"
LAUNCHER = BUILD / "launcher-host"
PACK = ROOT / "tools/package.py"
LAYOUT = ("apps", "data", "state", "state/manager", "trust", "trust/apps", "trust/keys", "manager")


def run(*args, **kwargs):
    return subprocess.run([str(a) for a in args], stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                          check=False, **kwargs)


def elf(content):
    out = bytearray(128)
    out[:7] = b"\x7fELF\x01\x01\x01"
    out[16:20] = b"\x02\x00\x28\x00"
    out[52:52 + len(content)] = content
    return bytes(out)


def zstd(data):
    result = run("zstd", "-19", "--zstd=wlog=23", "-q", "-c", input=data)
    assert result.returncode == 0, result.stderr
    return result.stdout


def sha(data):
    return hashlib.sha256(data).hexdigest()


def ustar(name, size=0, kind=b"0", mode=0o644, prefix="", magic=b"ustar\x0000", link="",
          checksum=None):
    """A ustar header block, its checksum right unless `checksum` is given."""
    block = bytearray(512)
    block[0:len(name)] = name.encode()
    block[100:108] = b"%07o\x00" % mode
    block[108:124] = b"0000000\x000000000\x00"
    block[124:136] = b"%011o\x00" % size
    block[136:148] = b"00000000000\x00"
    block[148:156] = b" " * 8
    block[156:157] = kind
    block[157:157 + len(link)] = link.encode()
    block[257:265] = magic
    block[345:345 + len(prefix)] = prefix.encode()
    block[148:156] = b"%06o\x00 " % (sum(block) if checksum is None else checksum)
    return bytes(block)


def entry(name, data=b"", **fields):
    return ustar(name, size=len(data), **fields) + data + bytes(-len(data) % 512)


END = bytes(1024)


def archive(files):
    """A ustar archive of (path, bytes, mode) files, as the packer writes it."""
    buffer = io.BytesIO()
    with tarfile.open(fileobj=buffer, mode="w", format=tarfile.USTAR_FORMAT) as tar:
        for path, data, mode in files:
            info = tarfile.TarInfo(path)
            info.size, info.mode = len(data), mode
            tar.addfile(info, io.BytesIO(data))
    return buffer.getvalue()


def build(key, exe, tar, sequence=2, assets=None):
    """A signed NBTMGR2 package carrying the archive `tar`; `assets` replaces the
    manifest's asset lines, to test the car's checks."""
    head, frame = zstd(exe), zstd(tar)
    payload = head + frame
    if assets is None:
        assets = (f"executable_stored={len(head)}\nassets_size={len(tar)}\n"
                  f"assets_sha256={sha(tar)}\n")
    manifest = (f"app=test\npackage={'ab' * 16}\nversion=v{sequence}\nsequence={sequence}\n"
                f"platform=qnx6.5-armv7le\ncompat=demo-1\nsize={len(exe)}\nsha256={sha(exe)}\n"
                f"stored_size={len(payload)}\nstored_sha256={sha(payload)}\n" + assets).encode()
    header = struct.pack(">8sIIQ", b"NBTMGR2\n", len(manifest), 384, len(payload))
    signature = run("openssl", "dgst", "-sha256", "-sign", key, input=header + manifest)
    assert signature.returncode == 0, signature.stderr
    return header + manifest + signature.stdout + payload


def manifest_of(package):
    size = struct.unpack(">I", package[8:12])[0]
    return dict(line.split("=", 1) for line in package[24:24 + size].decode().splitlines())


def archive_of(package):
    """The asset archive a package carries, decompressed."""
    fields = manifest_of(package)
    start = 24 + struct.unpack(">I", package[8:12])[0] + 384 + int(fields["executable_stored"])
    result = run("zstd", "-d", "-q", "-c", input=package[start:])
    assert result.returncode == 0, result.stderr
    return result.stdout


class KeyFixture(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.keys = tempfile.TemporaryDirectory()
        cls.key = Path(cls.keys.name) / "key.pem"
        cls.public = Path(cls.keys.name) / "public.pem"
        for args in (("openssl", "genpkey", "-algorithm", "RSA", "-pkeyopt", "rsa_keygen_bits:3072",
                      "-out", cls.key), ("openssl", "pkey", "-in", cls.key, "-pubout", "-out", cls.public)):
            result = run(*args)
            if result.returncode:
                raise RuntimeError(result.stderr.decode())

    @classmethod
    def tearDownClass(cls):
        cls.keys.cleanup()

    def setUp(self):
        self.enterContext(mock.patch.dict(os.environ, {"NBT_TEST_APPS_KEY": str(self.public)}))
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self.tmp.name)

    def tearDown(self):
        self.tmp.cleanup()

    def folder(self, name, files):
        """A folder of asset files {path: bytes}; names ending in .sh are executable."""
        base = self.dir / name
        for path, data in files.items():
            target = base / path
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(data)
            target.chmod(0o755 if path.endswith(".sh") else 0o644)
        return base

    def pack(self, output, payload, sequence, *args):
        source = self.dir / "source"
        source.write_bytes(payload)
        output.unlink(missing_ok=True)
        return run("python3", PACK, "--app", "test", "--version", f"v{sequence}", "--sequence", sequence,
                   "--compat", "demo-1", "--key", self.key, "--output", output, *args, source)


ASSETS_A = {"readme.txt": b"first assets\n" * 50, "levels/one/map.bin": bytes(range(256)) * 40,
            "levels/empty": b"", "bin/run.sh": b"#!/bin/sh\necho one\n"}
ASSETS_B = {"readme.txt": b"second assets\n", "sounds/beep.raw": bytes(4096)}


class AssetPackageTests(KeyFixture):
    def verify(self, data):
        path = self.dir / "candidate.nbt"
        path.write_bytes(data)
        return run(VERIFY, path, self.public, "test", "demo-1")

    def test_packer_writes_a_tar_zst_the_manager_reads(self):
        output = self.dir / "t.nbt"
        result = self.pack(output, elf(b"exe"), 2, "--assets", self.folder("a", ASSETS_A))
        self.assertEqual(result.returncode, 0, result.stderr)
        checked = run(VERIFY, output, self.public, "test", "demo-1")
        self.assertEqual(checked.returncode, 0, checked.stderr)
        self.assertIn(b"format=NBTMGR2\n", checked.stdout)
        tar = archive_of(output.read_bytes())
        self.assertIn(f"assets_size={len(tar)}\n".encode(), checked.stdout)
        with tarfile.open(fileobj=io.BytesIO(tar), format=tarfile.USTAR_FORMAT) as opened:
            members = opened.getmembers()
            self.assertEqual([m.name for m in members], sorted(ASSETS_A))
            for m in members:
                self.assertEqual(opened.extractfile(m).read(), ASSETS_A[m.name])
                self.assertEqual(m.mode, 0o755 if m.name.endswith(".sh") else 0o644)
                self.assertEqual((m.uid, m.gid, m.mtime, m.uname, m.gname), (0, 0, 0, "", ""))
        # The same files give the same archive.
        again = self.dir / "again.nbt"
        self.assertEqual(self.pack(again, elf(b"exe"), 2, "--assets", self.folder("a", ASSETS_A)).returncode, 0)
        self.assertEqual(archive_of(again.read_bytes()), tar)
        # Without assets the package is what it was.
        plain = self.dir / "plain.nbt"
        self.assertEqual(self.pack(plain, elf(b"exe"), 2).returncode, 0)
        self.assertNotIn(b"assets", plain.read_bytes()[:2048])

    def test_packer_refusals(self):
        bad = {"name with space": {"a b": b"x"}, "dot": {".hidden": b"x"},
               "deep": {"/".join("d" * 9) + "/f": b"x"}, "long name": {"n" * 65: b"x"},
               "empty folder": {}}
        for label, files in bad.items():
            with self.subTest(label=label):
                folder = self.folder(label.replace(" ", "-"), files)
                folder.mkdir(exist_ok=True)
                output = self.dir / "refused.nbt"
                self.assertNotEqual(self.pack(output, elf(b"exe"), 2, "--assets", folder).returncode, 0)
                self.assertFalse(output.exists())
        output = self.dir / "refused.nbt"
        result = self.pack(output, elf(b"exe"), 2, "--compress", "none",
                           "--assets", self.folder("ok", {"a": b"x"}))
        self.assertIn(b"--assets needs --compress zstd", result.stderr)
        # The same path from two folders, or a file where another needs a folder.
        result = self.pack(output, elf(b"exe"), 2, "--assets", self.folder("one", {"a": b"x"}),
                           "--assets", self.folder("two", {"a/b": b"y"}))
        self.assertIn(b"a file where another needs a folder", result.stderr)

    def test_signed_but_malformed_asset_lines_are_refused(self):
        tar = archive([("a.txt", b"alpha", 0o644)])
        self.assertEqual(self.verify(build(self.key, elf(b"exe"), tar)).returncode, 0)
        head = len(zstd(elf(b"exe")))
        stored = head + len(zstd(tar))
        cases = {
            "no executable": f"executable_stored=0\nassets_size={len(tar)}\nassets_sha256={sha(tar)}\n",
            "no archive": f"executable_stored={stored}\nassets_size={len(tar)}\nassets_sha256={sha(tar)}\n",
            "not whole blocks": f"executable_stored={head}\nassets_size={len(tar) + 1}\nassets_sha256={sha(tar)}\n",
            "too small": f"executable_stored={head}\nassets_size=512\nassets_sha256={sha(tar)}\n",
            "too large": f"executable_stored={head}\nassets_size={256 * 1024 * 1024 + 512}\n"
                         f"assets_sha256={sha(tar)}\n",
            "leading zero": f"executable_stored=0{head}\nassets_size={len(tar)}\nassets_sha256={sha(tar)}\n",
            "short digest": f"executable_stored={head}\nassets_size={len(tar)}\nassets_sha256=ab\n",
            "no digest": f"executable_stored={head}\nassets_size={len(tar)}\n",
            "old index lines": f"executable_stored={head}\nassets=1\nassets_size={len(tar)}\n"
                               f"assets_sha256={sha(tar)}\n",
        }
        for label, lines in cases.items():
            with self.subTest(label=label):
                self.assertEqual(self.verify(build(self.key, elf(b"exe"), tar, assets=lines)).returncode, 1)


class DescriptionTests(KeyFixture):
    """The package description comes from the application's repository and is
    read beside the signing key: it cannot name files of the runner."""

    def test_a_description_names_no_folder_or_other_file(self):
        folder = self.folder("runner", {"nbt-signing.key": b"secret"})
        other = self.dir / "other.args"
        other.write_text(f"--assets\n{folder}\n")
        for lines in (f"--assets\n{folder}", f"--assets={folder}", f"--asset\n{folder}", f"--asset={folder}",
                      f"@{other}"):
            with self.subTest(lines=lines):
                description = self.dir / "package.args"
                description.write_text(lines + "\n")
                output = self.dir / "refused.nbt"
                self.assertNotEqual(self.pack(output, elf(b"exe"), 1, f"@{description}").returncode, 0)
                self.assertFalse(output.exists())


class AssetTransactionTests(KeyFixture):
    """Updates through transaction-probe, as test_transaction.py."""

    def setUp(self):
        super().setUp()
        self.root = self.dir / "managed"
        for part in ("data/test", "apps/test/bin", "state/test", "trust/apps", "trust/keys"):
            (self.root / part).mkdir(parents=True, exist_ok=True)
        for path in [self.root, *self.root.rglob("*")]:
            path.chmod(0o700)
        self.active = self.root / "apps/test/bin/app"
        self.assets = self.root / "apps/test/assets"
        self.state = self.root / "state/test"
        self.v1, self.v2, self.v3 = elf(b"one"), elf(b"two"), elf(b"three")
        self.active.write_bytes(self.v1)
        self.active.chmod(0o700)
        self.private(self.state / "installed",
                     ("NBTSTATE1\nsequence=00000000000000000001\nhighwater=00000000000000000001\n"
                      f"version=v1\nsha256={sha(self.v1)}\n").encode())
        self.private(self.root / "trust/apps/test.conf", b"NBTAPP1\ncompat=demo-1\n")

    @staticmethod
    def private(path, data):
        path.write_bytes(data)
        path.chmod(0o600)

    def upload(self, payload, sequence, files=None):
        output = self.state / "upload"
        args = ["--assets", self.folder(f"assets-{sequence}", files)] if files else []
        result = self.pack(output, payload, sequence, *args)
        self.assertEqual(result.returncode, 0, result.stderr)
        output.chmod(0o600)

    def command(self, command, fault=None):
        env = dict(os.environ, NBT_TEST_FAULT=fault) if fault else None
        return run(PROBE, self.root, "test", command, env=env)

    def installed_assets(self):
        if not self.assets.exists():
            return None
        return {p.relative_to(self.assets).as_posix(): p.read_bytes()
                for p in self.assets.rglob("*") if p.is_file()}

    def leftovers(self):
        return list(self.state.glob("tx-*")) + list((self.root / "apps/test").glob(".assets-*"))

    def test_update_installs_assets_beside_the_executable(self):
        self.upload(self.v2, 2, ASSETS_A)
        result = self.command("begin")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.installed_assets(), ASSETS_A)
        self.assertEqual(stat.S_IMODE((self.assets / "bin/run.sh").stat().st_mode), 0o700)
        self.assertEqual(stat.S_IMODE((self.assets / "readme.txt").stat().st_mode), 0o600)
        self.assertEqual(stat.S_IMODE((self.assets / "levels/one").stat().st_mode), 0o700)
        self.assertTrue((self.state / "journal").read_bytes().startswith(b"NBTJ7\n"))
        self.assertIn(f"NBT_ASSETS_DIR={self.assets}\n".encode(), self.command("candidate-env").stdout)
        self.assertEqual(self.command("confirm").returncode, 0)
        record = (self.state / "installed").read_text()
        self.assertTrue(record.startswith("NBTSTATE7\n"), record)
        self.assertRegex(record, r"\nassets=[0-9a-f]{64}\n\Z")
        self.assertIn(f"NBT_ASSETS_DIR={self.assets}\n".encode(), self.command("env").stdout)
        self.assertEqual(self.leftovers(), [])
        # The next update replaces them whole; the previous ones go once it is confirmed.
        self.upload(self.v3, 3, ASSETS_B)
        self.assertEqual(self.command("begin").returncode, 0)
        self.assertEqual(self.installed_assets(), ASSETS_B)
        self.assertEqual(len(list(self.state.glob("tx-*/old-assets"))), 1)
        self.assertEqual(self.command("confirm").returncode, 0)
        self.assertEqual(self.leftovers(), [])
        # And an update without assets removes them.
        self.upload(self.v2, 4)
        self.assertEqual(self.command("begin").returncode, 0)
        self.assertIsNone(self.installed_assets())
        self.assertNotIn(b"NBT_ASSETS_DIR=", self.command("candidate-env").stdout)
        self.assertEqual(self.command("confirm").returncode, 0)
        self.assertTrue((self.state / "installed").read_bytes().startswith(b"NBTSTATE1\n"))
        self.assertEqual(self.leftovers(), [])

    def test_every_interrupted_step_restores_the_previous_files(self):
        steps = ("candidate", "prepared", "backed-up-rename", "backed-up", "installed-rename", "installed")
        for before, after in ((None, ASSETS_A), (ASSETS_A, ASSETS_B), (ASSETS_A, None)):
            for step in steps:
                with self.subTest(before=bool(before), after=bool(after), step=step):
                    self.tearDown()
                    self.setUp()
                    if before:
                        self.upload(self.v2, 2, before)
                        self.assertEqual(self.command("begin").returncode, 0)
                        self.assertEqual(self.command("confirm").returncode, 0)
                    expected = self.active.read_bytes()
                    record = (self.state / "installed").read_bytes()
                    self.upload(self.v3, 3, after)
                    self.assertEqual(self.command("begin", fault=step).returncode, 91)
                    result = self.command("recover")
                    self.assertEqual(result.returncode, 0, result.stderr)
                    self.assertEqual(self.active.read_bytes(), expected)
                    self.assertEqual(self.installed_assets(), before)
                    self.assertEqual((self.state / "installed").read_bytes(), record)
                    self.assertEqual(self.leftovers(), [])

    def test_interrupted_recovery_is_repeated(self):
        for step in ("recovery-restored", "recovery-assets", "recovery-cleaned", "recovery-finished"):
            with self.subTest(step=step):
                self.tearDown()
                self.setUp()
                self.upload(self.v2, 2, ASSETS_A)
                self.assertEqual(self.command("begin").returncode, 0)
                self.assertEqual(self.command("confirm").returncode, 0)
                self.upload(self.v3, 3, ASSETS_B)
                self.assertEqual(self.command("begin").returncode, 0)
                self.assertEqual(self.command("recover", fault=step).returncode, 91)
                self.assertEqual(self.command("recover").returncode, 0)
                self.assertEqual(self.installed_assets(), ASSETS_A)
                self.assertEqual(self.active.read_bytes(), self.v2)
                self.assertEqual(self.leftovers(), [])

    def refused(self, tar, assets=None):
        """An update whose archive is signed but not one the car extracts:
        refused before anything changes, nothing left once recovered."""
        self.private(self.state / "upload", build(self.key, self.v2, tar, assets=assets))
        result = self.command("begin")
        self.assertEqual(result.returncode, 1)
        self.assertIn(b"cannot stage executable", result.stderr)
        self.assertEqual(self.active.read_bytes(), self.v1)
        self.assertIsNone(self.installed_assets())
        self.assertEqual(self.command("recover").returncode, 0)
        self.assertEqual(self.leftovers(), [])

    def test_archives_the_car_does_not_extract_change_nothing(self):
        ok = entry("a.txt", b"alpha")
        cases = {
            "symbolic link": ok + entry("b", kind=b"2", link="a.txt") + END,
            "hard link": ok + entry("b", kind=b"1", link="a.txt") + END,
            "device": ok + entry("b", kind=b"3") + END,
            "fifo": ok + entry("b", kind=b"6") + END,
            "pax header": entry("pax", b"20 path=b/../../x\n", kind=b"x") + ok + END,
            "gnu long name": entry("././@LongLink", b"x" * 120 + b"\0", kind=b"L") + ok + END,
            "gnu magic": ok + entry("b", b"beta", magic=b"ustar  \x00") + END,
            "bad checksum": ok + entry("b", b"beta", checksum=1) + END,
            "parent": ok + entry("../b", b"beta") + END,
            "parent in prefix": ok + entry("b", b"beta", prefix="..") + END,
            "absolute": ok + entry("/b", b"beta") + END,
            "dot name": ok + entry(".b", b"beta") + END,
            "empty name": ok + entry("a//b", b"beta") + END,
            "space": ok + entry("a b", b"beta") + END,
            "duplicate": ok + entry("a.txt", b"again") + END,
            "file then folder": ok + entry("a.txt/b", b"beta") + END,
            "folder over file": ok + entry("a.txt/", kind=b"5") + END,
            "link name on a file": ok + entry("b", b"beta", link="a.txt") + END,
            "folder with data": ok + entry("d/", b"x", kind=b"5") + END,
            "no end": ok,
            "one end block": ok + bytes(512),
            "data after the end": ok + END + entry("b", b"beta") + END,
            "folders only": entry("d/", kind=b"5") + END,
            "empty archive": END,
        }
        for label, tar in cases.items():
            with self.subTest(label=label):
                self.tearDown()
                self.setUp()
                self.refused(tar)
        # The archive's bytes differ from the signed digest.
        tar = archive([("a.txt", b"alpha", 0o644)])
        self.refused(tar, assets=f"executable_stored={len(zstd(self.v2))}\nassets_size={len(tar)}\n"
                                 f"assets_sha256={sha(b'other')}\n")
        self.upload(self.v2, 2, ASSETS_A)  # and the next update installs
        self.assertEqual(self.command("begin").returncode, 0)
        self.assertEqual(self.command("confirm").returncode, 0)
        self.assertEqual(self.installed_assets(), ASSETS_A)

    def test_folders_and_long_paths_in_an_archive(self):
        long = "d" * 60 + "/" + "e" * 60
        tar = (entry("levels/", kind=b"5", mode=0o755) + entry("levels/one", b"1") +
               entry("levels/", kind=b"5") + entry("f.txt", b"far", prefix=long) +
               entry("tools/x", b"#!", mode=0o750) + entry("empty") + END)
        self.private(self.state / "upload", build(self.key, self.v2, tar))
        result = self.command("begin")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.installed_assets(), {"levels/one": b"1", f"{long}/f.txt": b"far",
                                                   "tools/x": b"#!", "empty": b""})
        self.assertEqual(stat.S_IMODE((self.assets / "tools/x").stat().st_mode), 0o700)
        self.assertEqual(stat.S_IMODE((self.assets / "levels").stat().st_mode), 0o700)
        self.assertEqual(stat.S_IMODE((self.assets / "empty").stat().st_mode), 0o600)

    def test_a_folder_the_record_does_not_name_is_not_kept(self):
        stray = self.assets / "stray"
        stray.parent.mkdir(mode=0o700)
        stray.write_bytes(b"left behind")
        self.upload(self.v2, 2)
        self.assertEqual(self.command("begin").returncode, 0)
        self.assertIsNone(self.installed_assets())
        self.assertEqual(self.command("confirm").returncode, 0)


class AssetProvisionTests(KeyFixture):
    """A first install through the launcher's --provision-app."""

    def setUp(self):
        super().setUp()
        self.root = self.dir / "root"
        self.root.mkdir(mode=0o700)
        for part in LAYOUT:
            (self.root / part).mkdir(mode=0o700)
        (self.root / "state/manager/operation.lock").touch(mode=0o600)

    def provision(self, package):
        key = self.public.read_bytes()
        return run(LAUNCHER, "--provision-app", "test", "demo-1", len(key), len(package), sha(package),
                   input=key + package, env=dict(os.environ, NBT_TEST_MANAGER_ROOT=str(self.root)),
                   timeout=60)

    def test_first_install_writes_assets_and_a_failed_one_leaves_nothing(self):
        tar = archive([("a.txt", b"alpha", 0o644), ("tools/b.sh", b"#!/bin/sh\n", 0o755)])
        broken = archive([("a.txt", b"alpha", 0o644), ("../b.sh", b"#!/bin/sh\n", 0o755)])
        result = self.provision(build(self.key, elf(b"one"), broken))
        self.assertEqual(result.returncode, 1)
        self.assertFalse((self.root / "apps/test").exists())
        self.assertFalse((self.root / "trust/apps/test.conf").exists())
        result = self.provision(build(self.key, elf(b"one"), tar))
        self.assertEqual((result.returncode, result.stdout), (0, b"PROVISIONED\n"), result.stderr)
        self.assertEqual((self.root / "apps/test/assets/a.txt").read_bytes(), b"alpha")
        self.assertEqual(stat.S_IMODE((self.root / "apps/test/assets/tools/b.sh").stat().st_mode), 0o700)
        self.assertTrue((self.root / "state/test/installed").read_bytes().startswith(b"NBTSTATE7\n"))


if __name__ == "__main__":
    unittest.main()
