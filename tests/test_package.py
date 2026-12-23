# SPDX-License-Identifier: MPL-2.0
import hashlib
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]
PACK = ROOT / "tools/package.py"
BUNDLE = ROOT / "tools/prepare_bundle.py"
VERIFY = Path(os.environ.get("NBT_BUILD_DIR", ROOT / "build")) / "nbt-verify"


def run(*args, input=None):
    return subprocess.run([str(a) for a in args], input=input, stdout=subprocess.PIPE,
                          stderr=subprocess.PIPE, check=False)


class PackageTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.path = Path(cls.tmp.name)
        for name in ("key", "other"):
            key = cls.path / (name + ".pem")
            result = run("openssl", "genpkey", "-algorithm", "RSA", "-pkeyopt",
                         "rsa_keygen_bits:3072", "-out", key)
            if result.returncode:
                raise RuntimeError(result.stderr.decode())
            result = run("openssl", "pkey", "-in", key, "-pubout", "-out",
                         cls.path / (name + ".pub"))
            if result.returncode:
                raise RuntimeError(result.stderr.decode())
        elf = bytearray(128)
        elf[:7] = b"\x7fELF\x01\x01\x01"
        elf[16:20] = b"\x02\x00\x28\x00"
        elf[52:] = bytes(range(76))
        cls.elf = bytes(elf)
        (cls.path / "app").write_bytes(cls.elf)
        # NBTMGR1, which the manifest tests below re-sign; CompressedPackageTests
        # covers NBTMGR2, the packer's default.
        cls.good = cls.path / "good.nbt"
        result = run("python3", PACK, "--app", "test", "--version", "v1", "--sequence", "1",
                     "--compat", "demo-1", "--key", cls.path / "key.pem", "--output", cls.good,
                     "--compress", "none", cls.path / "app")
        if result.returncode:
            raise RuntimeError(result.stderr.decode())

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def verify(self, data, key="key.pub", app="test", compat="demo-1"):
        path = self.path / "candidate.nbt"
        path.write_bytes(data)
        return run(VERIFY, path, self.path / key, app, compat)

    def signed_package(self, manifest, payload=None):
        if payload is None:
            payload = self.elf
        header = struct.pack(">8sIIQ", b"NBTMGR1\n", len(manifest), 384, len(payload))
        signature = run("openssl", "dgst", "-sha256", "-sign", self.path / "key.pem",
                        input=header + manifest)
        self.assertEqual(signature.returncode, 0, signature.stderr)
        return header + manifest + signature.stdout + payload

    def test_valid_and_identity(self):
        data = self.good.read_bytes()
        valid = self.verify(data)
        self.assertEqual(valid.returncode, 0, valid.stderr)
        self.assertIn(b"app=test\nversion=v1\nsequence=1\n", valid.stdout)
        self.assertIn(hashlib.sha256(data).hexdigest().encode(), valid.stdout)
        self.assertEqual(self.verify(data, key="other.pub").returncode, 1)
        self.assertEqual(self.verify(data, app="other").returncode, 1)
        self.assertEqual(self.verify(data, compat="wrong").returncode, 1)

    def test_original_nbt_platform(self):
        """qnx6.5-x86 packages carry i386 programs; a manager takes only its own unit's."""
        folder = Path(tempfile.mkdtemp(dir=self.path))
        x86 = bytearray(self.elf)
        x86[18] = 3  # EM_386
        (folder / "x86-app").write_bytes(x86)
        output = folder / "x86.nbt"
        base = ("python3", PACK, "--app", "test", "--version", "v1", "--sequence", "1",
                "--compat", "demo-1", "--key", self.path / "key.pem", "--output", output,
                "--compress", "none")
        refused = run(*base, "--platform", "qnx6.5-x86", self.path / "app")
        self.assertNotEqual(refused.returncode, 0)
        self.assertIn(b"x86 ELF", refused.stderr)
        self.assertNotEqual(run(*base, folder / "x86-app").returncode, 0)
        self.assertNotEqual(run(*base, "--platform", "qnx6.6-x86", folder / "x86-app").returncode, 0)
        made = run(*base, "--platform", "qnx6.5-x86", folder / "x86-app")
        self.assertEqual(made.returncode, 0, made.stderr)
        data = output.read_bytes()
        self.assertIn(b"\nplatform=qnx6.5-x86\n", data)
        args = (output, self.path / "key.pub", "test", "demo-1")
        self.assertEqual(run(VERIFY, *args).returncode, 1)  # an Evo manager
        valid = run(VERIFY, "--platform", "qnx6.5-x86", *args)
        self.assertEqual(valid.returncode, 0, valid.stderr)
        self.assertEqual(run(VERIFY, "--platform", "qnx6.5-x86", self.good, *args[1:]).returncode, 1)
        evo = run(VERIFY, "--platform", "qnx6.5-armv7le", self.good, *args[1:])
        self.assertEqual(evo.returncode, 0, evo.stderr)
        self.assertEqual(run(VERIFY, "--platform", "x86", *args).returncode, 2)

    def test_entrynav2_platform(self):
        """Its programs are hard-float; it also takes the NBT EVO's applications nbt-runner runs."""
        folder = Path(tempfile.mkdtemp(dir=self.path))
        native = bytearray(self.elf)
        native[36:40] = (0x05000400).to_bytes(4, "little")
        (folder / "native").write_bytes(native)
        output = folder / "native.nbt"
        base = (sys.executable, ROOT / "tools/package.py", "--app", "test", "--version", "v1", "--sequence", "1",
                "--compat", "demo-1", "--key", self.path / "key.pem", "--platform", "linux3.12-armv7hf")
        refused = run(*base, "--output", output, self.path / "app")
        self.assertIn(b"hard-float ARM ELF", refused.stderr)
        made = run(*base, "--output", output, folder / "native")
        self.assertEqual(made.returncode, 0, made.stderr)
        args = (self.path / "key.pub", "test", "demo-1")
        entrynav2 = (VERIFY, "--platform", "linux3.12-armv7hf")
        self.assertEqual(run(*entrynav2, output, *args).returncode, 0)
        self.assertEqual(run(VERIFY, output, *args).returncode, 1)  # an NBT EVO manager
        self.assertEqual(run(*entrynav2, self.good, *args).returncode, 1)  # the NBT EVO's own program

    def test_prepare_bundle_uses_only_verified_release(self):
        output = self.path / "bundle"
        args = ("python3", BUNDLE, "--app", "test", "--compat", "demo-1",
                "--package", self.good, "--public-key", self.path / "key.pub",
                "--worker", self.path / "app", "--verifier", VERIFY, "--output", output)
        result = run(*args)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual((output / "apps/test/bin/app").read_bytes(), self.elf)
        self.assertIn(hashlib.sha256(self.elf).hexdigest().encode(),
                      (output / "state/test/installed").read_bytes())
        self.assertEqual((output / "data/test/settings").read_text(), "NBTVALUES1\n")
        self.assertEqual((output / "state/test/settings.schema").read_text(), "NBTSETTINGS1\n")
        self.assertEqual(run(*args).returncode, 1)
        invalid = self.path / "invalid-bundle"
        bad = run("python3", BUNDLE, "--app", "test", "--compat", "demo-1",
                  "--package", self.good, "--public-key", self.path / "other.pub",
                  "--worker", self.path / "app", "--verifier", VERIFY, "--output", invalid)
        self.assertEqual(bad.returncode, 1)
        self.assertFalse(invalid.exists())

    def test_offline_bundle_preserves_signed_settings(self):
        data = self.good.read_bytes()
        length = struct.unpack(">I", data[8:12])[0]
        declared = self.path / "declared"
        declared.write_bytes(self.signed_package(data[24:24 + length] +
                             b"setting=background|Background color|red|blue,red\n", self.elf))
        output = self.path / "declared-bundle"
        result = run("python3", BUNDLE, "--app", "test", "--compat", "demo-1", "--package", declared,
                     "--public-key", self.path / "key.pub", "--worker", self.path / "app",
                     "--verifier", VERIFY, "--output", output)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual((output / "data/test/settings").read_text(), "NBTVALUES1\nbackground=red\n")
        self.assertEqual((output / "state/test/settings.schema").read_text(),
                         "NBTSETTINGS1\nsetting=background|Background color|red|blue,red\n")

    def test_tampering_truncation_and_trailing_data(self):
        data = self.good.read_bytes()
        length = struct.unpack(">I", data[8:12])[0]
        for position in (0, 24, 24 + length, len(data) - 1):
            changed = bytearray(data)
            changed[position] ^= 1
            with self.subTest(position=position):
                self.assertEqual(self.verify(changed).returncode, 1)
        for cut in (1, 23, 24, 24 + length, len(data) - 1):
            with self.subTest(cut=cut):
                self.assertEqual(self.verify(data[:cut]).returncode, 1)
        self.assertEqual(self.verify(data + b"x").returncode, 1)

    def test_signed_malformed_manifest_and_non_arm_payload(self):
        data = self.good.read_bytes()
        length = struct.unpack(">I", data[8:12])[0]
        manifest = data[24:24 + length]
        for changed in (manifest.replace(b"app=test\n", b"app=test\napp=test\n"),
                        manifest.replace(b"sequence=1\n", b"sequence=01\n"),
                        manifest.replace(b"compat=demo-1\n", b"compat=../../etc\n"),
                        manifest.replace(b"version=v1\n", b"version=v1\x00\n")):
            self.assertEqual(self.verify(self.signed_package(changed)).returncode, 1)
        payload = bytearray(self.elf)
        payload[18] = 62
        changed = manifest.replace(hashlib.sha256(self.elf).hexdigest().encode(),
                                   hashlib.sha256(payload).hexdigest().encode())
        self.assertEqual(self.verify(self.signed_package(changed, payload)).returncode, 1)

    def test_signed_manifest_boundaries(self):
        data = self.good.read_bytes()
        length = struct.unpack(">I", data[8:12])[0]
        manifest = data[24:24 + length]
        variants = [
            manifest.replace(b"app=test", b"app=" + b"a" * count)
            for count in (0, 49, 100, 1000, 1800)
        ]
        variants += [manifest.replace(b"sequence=1", b"sequence=" + value) for value in
                     (b"0", b"18446744073709551616", b"-1", b"1" * 300)]
        variants += [manifest[:i] + b"\n" + manifest[i:] for i in range(0, len(manifest), 13)]
        for changed in variants:
            with self.subTest(length=len(changed)):
                self.assertEqual(self.verify(self.signed_package(changed)).returncode, 1)

    def test_bridge_declarations_are_signed_and_strict(self):
        data = self.good.read_bytes()
        length = struct.unpack(">I", data[8:12])[0]
        manifest = data[24:24 + length]
        valid = b"bridge=1.0\nbridge-uses=show,status\nbridge-optional=hold,future-cap\n"
        self.assertEqual(self.verify(self.signed_package(manifest + valid)).returncode, 0)
        self.assertEqual(self.verify(self.signed_package(manifest + valid.replace(b"1.0", b"65535.65535"))).returncode, 0)
        invalid = [valid + valid, valid.replace(b"1.0", b"01.0"), valid.replace(b"1.0", b"0.1"),
                   valid.replace(b"1.0", b"1.65536"), valid.replace(b"show,status", b"show,show"),
                   valid.replace(b"hold,future-cap", b"show"), valid.replace(b"hold,future-cap", b"hold,"),
                   b"bridge-uses=show\n", b"bridge=1.0\n", valid + b"unknown=x\n",
                   valid.replace(b"show,status", b"a" * 256)]
        for extra in invalid:
            with self.subTest(extra=extra[:70]):
                self.assertEqual(self.verify(self.signed_package(manifest + extra)).returncode, 1)
        changed = bytearray(self.signed_package(manifest + valid))
        changed[24 + len(manifest) + 7] ^= 1
        self.assertEqual(self.verify(changed).returncode, 1)

    def test_declared_settings(self):
        data = self.good.read_bytes()
        length = struct.unpack(">I", data[8:12])[0]
        manifest = data[24:24 + length]
        background = b"setting=background|Background color|blue|blue,red,green,black\n"
        accepted = [background,
                    background + b"setting=size|Text size, in points|s|s,m,l\n",
                    b"".join(b"setting=k%d|L|a|a,b-c_d,ef0123456789\n" % i for i in range(12)),
                    b"setting=a|" + b"x" * 24 + b"|" + b"z" * 12 + b"|a,b,c,d,e," + b"z" * 12 + b"\n"]
        for extra in accepted:
            with self.subTest(extra=extra):
                result = self.verify(self.signed_package(manifest + extra))
                self.assertEqual(result.returncode, 0, result.stderr)
        rejected = [b"setting=\n", b"setting=background\n", b"other=1\n",
                    background + background,                                   # duplicate key
                    b"".join(b"setting=k%d|L|a|a\n" % i for i in range(13)),    # too many
                    b"setting=background|Background|pink|blue,red\n",          # default not a choice
                    b"setting=Background|B|a|a\n", b"setting=1x|B|a|a\n", b"setting=a-b|B|a|a\n",
                    b"setting=" + b"k" * 17 + b"|B|a|a\n",
                    b"setting=k||a|a\n", b"setting=k| B|a|a\n", b"setting=k|B |a|a\n",
                    b"setting=k|" + b"x" * 25 + b"|a|a\n", b"setting=k|B\tC|a|a\n",
                    b"setting=k|B|a|a|b\n", b"setting=k|B|a|\n", b"setting=k|B|a|a,,b\n",
                    b"setting=k|B|a|a,a\n", b"setting=k|B|a|a,b,c,d,e,f,g\n", b"setting=k|B|A|A\n",
                    b"setting=k|B|a|a," + b"z" * 13 + b"\n", b"setting=k|B|a|a"]
        for extra in rejected:
            with self.subTest(extra=extra):
                self.assertEqual(self.verify(self.signed_package(manifest + extra)).returncode, 1)
        # Settings come after sha256, never before.
        moved = manifest.replace(b"app=test\n", b"app=test\n" + background)
        self.assertEqual(self.verify(self.signed_package(moved)).returncode, 1)
        # The packer writes them, and refuses invalid ones.
        output = self.path / "settings.nbt"
        result = run("python3", PACK, "--app", "test", "--version", "v1", "--sequence", "1", "--compat", "demo-1",
                     "--key", self.path / "key.pem", "--output", output,
                     "--setting", "background|Background color|blue|blue,red,green,black", self.path / "app")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn(background, output.read_bytes())
        self.assertEqual(self.verify(output.read_bytes()).returncode, 0)
        for setting in ("background|Background|pink|blue", "a|B|a|a,a", "a|B|a", "A|B|a|a", "a| B|a|a"):
            with self.subTest(setting=setting):
                bad = self.path / "bad-settings.nbt"
                result = run("python3", PACK, "--app", "test", "--version", "v1", "--sequence", "1",
                             "--compat", "demo-1", "--key", self.path / "key.pem", "--output", bad,
                             "--setting", setting, self.path / "app")
                self.assertEqual(result.returncode, 2)
                self.assertFalse(bad.exists())

    def test_packer_settings_count_and_total_manifest_bound(self):
        base = ("python3", PACK, "--app", "test", "--version", "v1", "--sequence", "1", "--compat", "demo-1",
                "--key", self.path / "key.pem")
        for count, expected in ((12, 0), (13, 2)):
            output = self.path / f"settings-count-{count}"
            declarations = [argument for i in range(count) for argument in ("--setting", f"k{i}|L|a|a,b")]
            result = run(*base, "--output", output, *declarations, self.path / "app")
            self.assertEqual(result.returncode, expected, result.stderr)
            if not expected:
                self.assertEqual(self.verify(output.read_bytes()).returncode, 0)
            else:
                self.assertFalse(output.exists())
        # Individually valid settings still share the 2048-byte signed manifest
        # with large (valid) capability lists; reject before emitting a package.
        output = self.path / "settings-too-large"
        declarations = [argument for i in range(12) for argument in ("--setting",
            f"key{i:013d}|{'L' * 24}|abcdefghijkl|abcdefghijkl,bcdefghijklm,cdefghijklmn,defghijklmno,efghijklmnop,fghijklmnopq")]
        required = ",".join(f"required{i:015d}" for i in range(10))
        optional = ",".join(f"optional{i:015d}" for i in range(10))
        result = run(*base, "--output", output, "--bridge", "1.0", "--bridge-uses", required,
                     "--bridge-optional", optional, *declarations, self.path / "app")
        self.assertEqual(result.returncode, 2)
        self.assertIn(b"manifest exceeds 2048 bytes", result.stderr)
        self.assertFalse(output.exists())

    def test_packer_reads_an_argument_file(self):
        # Applications keep their description in one file: one argument per line,
        # spaces kept, blank lines and comments skipped. The same package results.
        args = self.path / "package.args"
        args.write_text("# test application\n--app\ntest\n\n--compat\ndemo-1\n"
                        "--setting\nbackground|Background color|blue|blue,red,green,black\n")
        output = self.path / "from-file.nbt"
        result = run("python3", PACK, f"@{args}", "--version", "v1", "--sequence", "1",
                     "--key", self.path / "key.pem", "--output", output, self.path / "app")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn(b"setting=background|Background color|blue|blue,red,green,black\n", output.read_bytes())
        self.assertEqual(self.verify(output.read_bytes()).returncode, 0)

    def test_packer_refuses_existing_output(self):
        target = self.path / "existing"
        target.write_bytes(b"preserve")
        result = run("python3", PACK, "--app", "test", "--version", "v1", "--sequence", "1",
                     "--compat", "demo-1", "--key", self.path / "key.pem", "--output", target,
                     self.path / "app")
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual(target.read_bytes(), b"preserve")

    def test_runner_declared_exactly_when_the_payload_has_the_nbt_note(self):
        """Built without the QNX SDP: bridge 1.7, runner required."""
        def payload(mode, elf_type):
            note = struct.pack("<III", 4, 12, 1) + b"NBT\0" + struct.pack("<III", 1, 1, mode)
            header = bytearray(52)
            header[:7] = b"\x7fELF\x01\x01\x01"
            struct.pack_into("<HHI", header, 16, elf_type, 40, 1)
            struct.pack_into("<I", header, 28, 52)
            struct.pack_into("<HHH", header, 40, 52, 32, 1)
            phdr = struct.pack("<IIIIIIII", 4, 84, 0, 0, len(note), len(note), 4, 4)
            return bytes(header) + phdr + note + b"code"
        module, guest = self.path / "app.so", self.path / "app.guest"
        module.write_bytes(payload(1, 3))
        guest.write_bytes(payload(2, 2))
        base = ["--app", "test", "--version", "v1", "--sequence", "1", "--compat", "demo-1",
                "--key", self.path / "key.pem"]
        for number, (source, extra, ok, message) in enumerate((
                (module, ["--bridge", "1.7", "--bridge-uses", "runner"], True, b""),
                (guest, ["--bridge", "1.7", "--bridge-uses", "runner,status"], True, b""),
                (module, [], False, b"declare --bridge 1.7 --bridge-uses runner"),
                (guest, ["--bridge", "1.6", "--bridge-uses", "status"], False, b"NBT ABI note (a guest)"),
                (module, ["--bridge", "1.6", "--bridge-uses", "runner"], False, b"runner requires bridge 1.7"),
                (module, ["--bridge", "1.7", "--bridge-optional", "runner"], False, b"never optional"),
                (module, ["--bridge", "1.10", "--bridge-uses", "runner", "--bridge-optional", "companion"], False,
                 b"companion with runner requires bridge 1.11"),
                (guest, ["--bridge", "1.11", "--bridge-uses", "runner", "--bridge-optional", "companion"], True, b""),
                (self.path / "app", ["--bridge", "1.7", "--bridge-uses", "runner"], False, b"no NBT ABI note"))):
            with self.subTest(number=number):
                output = self.path / f"runner-{number}.nbt"
                result = run("python3", PACK, *base, *extra, "--output", output, source)
                self.assertEqual(result.returncode == 0, ok, result.stderr)
                self.assertIn(message, result.stderr)
                if ok:
                    self.assertIn(b"bridge-uses=runner", output.read_bytes()[:2048])
        # A note whose mode does not match the ELF type is no note.
        mismatch = self.path / "mismatch.so"
        mismatch.write_bytes(payload(1, 2))
        result = run("python3", PACK, *base, "--bridge", "1.7", "--bridge-uses", "runner",
                     "--output", self.path / "mismatch.nbt", mismatch)
        self.assertNotEqual(result.returncode, 0)


class CompressedPackageTests(unittest.TestCase):
    """NBTMGR2: the executable as one zstd frame, both its digests signed."""

    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.path = Path(cls.tmp.name)
        key = cls.path / "key.pem"
        if run("openssl", "genpkey", "-algorithm", "RSA", "-pkeyopt", "rsa_keygen_bits:3072",
               "-out", key).returncode or run("openssl", "pkey", "-in", key, "-pubout", "-out",
                                              cls.path / "key.pub").returncode:
            raise RuntimeError("no test key")
        elf = bytearray(b"\x7fELF\x01\x01\x01" + bytes(9) + b"\x02\x00\x28\x00" + bytes(32))
        cls.elf = bytes(elf) + bytes(range(256)) * 4096 + b"tail"  # 1 MiB, compressible
        (cls.path / "app").write_bytes(cls.elf)
        cls.packed = cls.path / "packed.nbt"
        result = run("python3", PACK, "--app", "test", "--version", "v1", "--sequence", "1",
                     "--compat", "demo-1", "--key", key, "--output", cls.packed, cls.path / "app")
        if result.returncode:
            raise RuntimeError(result.stderr.decode())

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def verify(self, data):
        path = self.path / "candidate.nbt"
        path.write_bytes(data)
        return run(VERIFY, path, self.path / "key.pub", "test", "demo-1")

    def parts(self, data=None):
        data = data if data is not None else self.packed.read_bytes()
        length = struct.unpack(">I", data[8:12])[0]
        return data[24:24 + length], data[24 + length + 384:]

    def signed(self, manifest, stored, magic=b"NBTMGR2\n"):
        header = struct.pack(">8sIIQ", magic, len(manifest), 384, len(stored))
        signature = run("openssl", "dgst", "-sha256", "-sign", self.path / "key.pem", input=header + manifest)
        self.assertEqual(signature.returncode, 0, signature.stderr)
        return header + manifest + signature.stdout + stored

    def manifest_for(self, stored, payload=None):
        """The packed manifest describing `stored` (and `payload`) instead."""
        payload = self.elf if payload is None else payload
        manifest, _ = self.parts()
        lines = manifest.decode().splitlines()
        values = {"size": len(payload), "sha256": hashlib.sha256(payload).hexdigest(),
                  "stored_size": len(stored), "stored_sha256": hashlib.sha256(stored).hexdigest()}
        return "".join(f"{line.split('=')[0]}={values[line.split('=')[0]]}\n"
                       if line.split("=")[0] in values else line + "\n" for line in lines).encode()

    def zstd(self, data, *options):
        result = run("zstd", "-q", "-c", *options, input=data)
        self.assertEqual(result.returncode, 0, result.stderr)
        return result.stdout

    def test_the_default_is_zstd_and_verifies(self):
        data = self.packed.read_bytes()
        self.assertEqual(data[:8], b"NBTMGR2\n")
        manifest, stored = self.parts(data)
        self.assertLess(len(stored), len(self.elf) // 10)
        self.assertIn(b"size=%d\nsha256=%s\nstored_size=%d\nstored_sha256=%s\n" % (
            len(self.elf), hashlib.sha256(self.elf).hexdigest().encode(), len(stored),
            hashlib.sha256(stored).hexdigest().encode()), manifest)
        self.assertEqual(run("zstd", "-d", "-c", "-q", input=stored).stdout, self.elf)
        result = self.verify(data)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn(b"format=NBTMGR2\nsize=%d\nstored_size=%d\n" % (len(self.elf), len(stored)),
                      result.stdout)

    def test_tampering_truncation_and_trailing_data(self):
        data = self.packed.read_bytes()
        manifest, stored = self.parts(data)
        for position in (8, 24, 24 + len(manifest) + 384, len(data) - 1):
            changed = bytearray(data)
            changed[position] ^= 1
            with self.subTest(position=position):
                self.assertEqual(self.verify(changed).returncode, 1)
        self.assertEqual(self.verify(data + b"x").returncode, 1)
        self.assertEqual(self.verify(data[:-1]).returncode, 1)

    def test_signed_but_malformed_streams(self):
        """Signed stored bytes that do not decompress to the signed executable."""
        _, stored = self.parts()
        other = bytearray(self.elf)
        other[-1] ^= 1
        two_frames = self.zstd(self.elf[:1000]) + self.zstd(self.elf[1000:])
        wide = run("sh", "-c", "zstd -q -c --zstd=wlog=25 -", input=self.elf).stdout  # no size: window kept
        not_arm = bytearray(self.elf)
        not_arm[18] = 62
        cases = {
            "trailing bytes": (stored + b"\0", None),
            "two frames": (two_frames, None),
            "skippable frame after": (stored + struct.pack("<II", 0x184D2A50, 0), None),
            "other content": (self.zstd(bytes(other)), None),
            "shorter": (self.zstd(self.elf[:-1]), None),
            "window over 8 MiB": (wide, None),
            "not zstd": (self.elf, None),
        }
        for name, (candidate, payload) in cases.items():
            with self.subTest(name):
                manifest = self.manifest_for(candidate, payload)
                if name in ("other content", "shorter"):  # digest of the real executable kept
                    manifest = self.manifest_for(candidate)
                result = self.verify(self.signed(manifest, candidate))
                if result.returncode == 0:  # verified: the head decodes; the install must refuse it
                    package = self.path / "candidate.nbt"
                    copied = run(VERIFY, package, self.path / "key.pub", "test", "demo-1")
                    self.assertIn(name, ("other content", "shorter", "trailing bytes", "two frames",
                                         "skippable frame after", "window over 8 MiB"))
                    self.assertEqual(copied.returncode, 0)
                else:
                    self.assertEqual(result.returncode, 1)
        result = self.verify(self.signed(self.manifest_for(self.zstd(bytes(not_arm)), bytes(not_arm)),
                                         self.zstd(bytes(not_arm))))
        self.assertEqual(result.returncode, 1)

    def test_newer_formats_ask_for_a_newer_manager(self):
        manifest, stored = self.parts()
        for magic in (b"NBTMGR3\n", b"NBTMGR9\n"):
            with self.subTest(magic=magic):
                result = self.verify(self.signed(manifest, stored, magic))
                self.assertEqual(result.returncode, 1)
                self.assertIn(b"needs a newer NBT Manager", result.stderr)
        # NBTMGR1 under an NBTMGR2 manifest, and the other way round: refused.
        self.assertEqual(self.verify(self.signed(manifest, stored, b"NBTMGR1\n")).returncode, 1)

    def test_prepare_bundle_takes_the_executable_decompressed(self):
        output = self.path / "bundle"
        result = run("python3", BUNDLE, "--app", "test", "--compat", "demo-1", "--package", self.packed,
                     "--public-key", self.path / "key.pub", "--worker", self.path / "app",
                     "--verifier", VERIFY, "--output", output)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual((output / "apps/test/bin/app").read_bytes(), self.elf)

    def test_packer_options(self):
        plain = self.path / "plain.nbt"
        result = run("python3", PACK, "--app", "test", "--version", "v1", "--sequence", "1", "--compat",
                     "demo-1", "--key", self.path / "key.pem", "--output", plain, "--compress", "none",
                     self.path / "app")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(plain.read_bytes()[:8], b"NBTMGR1\n")
        self.assertNotIn(b"stored_", plain.read_bytes()[:2048])
        self.assertEqual(self.verify(plain.read_bytes()).returncode, 0)
        result = run("python3", PACK, "--app", "test", "--version", "v1", "--sequence", "1", "--compat",
                     "demo-1", "--key", self.path / "key.pem", "--output", self.path / "gzip.nbt",
                     "--compress", "gzip", self.path / "app")
        self.assertEqual(result.returncode, 2)
        # Without the zstd program: a clear error, no file.
        missing = self.path / "missing.nbt"
        result = subprocess.run([sys.executable, str(PACK), "--app", "test", "--version", "v1", "--sequence", "1",
                                 "--compat", "demo-1", "--key", str(self.path / "key.pem"), "--output",
                                 str(missing), str(self.path / "app")], capture_output=True, check=False,
                                env={**os.environ, "PATH": str(self.path / "empty")})
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse(missing.exists())


if __name__ == "__main__":
    unittest.main()
