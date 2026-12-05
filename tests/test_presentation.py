# SPDX-License-Identifier: MPL-2.0
"""Package-owned artwork format, bounds and namespace collisions."""
import binascii
import importlib.util
from pathlib import Path
import struct
import tempfile
import unittest
import zlib

spec = importlib.util.spec_from_file_location("presentation", Path(__file__).resolve().parents[1] / "tools/presentation.py")
presentation = importlib.util.module_from_spec(spec)
spec.loader.exec_module(presentation)


def chunk(kind, data):
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", binascii.crc32(kind + data) & 0xffffffff)


def icon(width=256, raw=None):
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, 256, 8, 6, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(raw if raw is not None else bytes(256 * 1025))) + chunk(b"IEND", b""))


class PresentationTest(unittest.TestCase):
    def test_strict_dimensions_pixels_crc_and_end(self):
        data = icon()
        self.assertEqual(presentation.png(data), data)
        for bad in (icon(65535), icon(raw=bytes(256 * 1025 + 1)), icon(raw=bytes(10)),
                    data[:-1], data + b"x", data[:40] + b"x" + data[41:]):
            with self.subTest(length=len(bad)), self.assertRaises(ValueError):
                presentation.png(bad)

    def test_owned_namespace_and_deterministic_first_entries(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder, "icon.png")
            path.write_bytes(icon())
            files = presentation.assets([("data/large", path, False)], path, "FinalBurn Neo")
            self.assertEqual([f[0] for f in files], ["nbt/icon.png", "nbt/name.txt", "data/large"])
            self.assertEqual(files[1][1].read_bytes(), b"FinalBurn Neo\n")
            for collision in ("nbt/icon.png", "nbt"):
                with self.assertRaises(ValueError):
                    presentation.assets([(collision, path, False)], path, None)
            for name in ("", " leading", "trailing ", "x" * 65, "two\nlines", "\u4e2d"):
                with self.assertRaises(ValueError):
                    presentation.assets([], None, name)

    def test_links_and_oversized_input(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder, "icon.png")
            path.write_bytes(icon())
            link = Path(folder, "link.png")
            link.symlink_to(path)
            with self.assertRaises(ValueError):
                presentation.assets([], link, None)
            path.write_bytes(bytes(presentation.ICON_MAX + 1))
            with self.assertRaises(ValueError):
                presentation.assets([], path, None)


class PackagedPresentationTest(unittest.TestCase):
    def test_signed_presentation_preview_and_installed_assets(self):
        import subprocess
        import os
        import test_assets
        build = Path(os.environ.get("NBT_BUILD_DIR", Path(__file__).resolve().parents[1] / "build"))
        with tempfile.TemporaryDirectory() as folder:
            work = Path(folder)
            root = work / "root"
            root.mkdir(mode=0o700)
            for path in test_assets.LAYOUT:
                (root / path).mkdir(parents=True, exist_ok=True, mode=0o700)
            key, public = work / "key.pem", work / "public.pem"
            subprocess.run(["openssl", "genpkey", "-algorithm", "RSA", "-pkeyopt", "rsa_keygen_bits:3072", "-out", str(key)], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            subprocess.run(["openssl", "pkey", "-in", str(key), "-pubout", "-out", str(public)], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            image = work / "icon.png"
            image.write_bytes(icon())
            executable = work / "app"
            executable.write_bytes(test_assets.elf(b"icon-test"))
            package = work / "app.nbt"
            subprocess.run(["python3", str(test_assets.PACK), "--app", "test", "--compat", "demo-1", "--version", "v1", "--sequence", "1", "--key", str(key), "--output", str(package), "--icon", str(image), "--name", "My application", str(executable)], check=True, capture_output=True)
            result = subprocess.run([str(build / "presentation-probe"), str(package), str(public), str(root)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(result.stdout.strip(), f"My application {image.stat().st_size}")
            cached = (root / "state/manager/presentation").read_bytes()
            self.assertTrue(cached.endswith(image.read_bytes()))
            self.assertEqual(cached[:8], b"NBTPRES1")
