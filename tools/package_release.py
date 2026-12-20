#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Create a signed manager release; the private key stays on this machine.

--compress zstd writes NBTRLS4: each component its own zstd frame, which only
a manager reading NBTRLS4 installs (docs/manager-release.md)."""

import argparse
import bridge
from package import PLATFORM, PLATFORMS, elf_machine, zstd_compress
from contextlib import ExitStack
import hashlib
import os
from pathlib import Path
import re
import struct
import subprocess
import tempfile

MAX_COMPONENT = 64 * 1024 * 1024
MAX_TOTAL = 128 * 1024 * 1024
TOKEN = re.compile(r"[a-z0-9_.-]{1,48}\Z")
# NBTRLS3: named components after the fixed roles (docs/manager-release.md).
NAME = re.compile(r"[a-z][a-z0-9_]{0,23}\Z")
MAX_EXTRA = 8
# Named components this manager knows as programs: (name, ELF types).
KNOWN_ELF = {"capture_lib": (b"\x03\x00",), "runner": (b"\x02\x00", b"\x03\x00")}
VERSION = re.compile(r"[A-Za-z0-9_.-]{1,48}\Z")
COMPONENTS_V1 = ("launcher", "gui", "worker", "plugin_lib", "plugin_manifest",
                 "plugin_xml", "plugin_text", "plugin_images")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("launcher", "gui", "worker", "plugin-dir", "key", "output"):
        parser.add_argument("--" + name, required=True, type=Path)
    parser.add_argument("--capture-lib", type=Path, help="optional ARM input-capture shim (alone: NBTRLS2)")
    parser.add_argument("--component", action="append", default=[], metavar="NAME=PATH",
                        help="a named component after the fixed roles (produces NBTRLS3), e.g. runner=build/nbt-runner")
    parser.add_argument("--version", required=True)
    parser.add_argument("--sequence", required=True, type=int)
    parser.add_argument("--compat", required=True)
    parser.add_argument("--bridge", action="append", help="served major.minor|capabilities (repeat in major order)")
    parser.add_argument("--no-bridge", action="store_true", help="legacy release serving no bridge")
    parser.add_argument("--platform", choices=sorted(PLATFORMS), default=PLATFORM,
                        help="the head unit: qnx6.5-armv7le (NBT Evo, the default) or qnx6.5-x86 (the original NBT)")
    parser.add_argument("--compress", choices=("none", "zstd"), default="none",
                        help="zstd: every component compressed (NBTRLS4: only managers listing it in /v1/manager read it)")
    args = parser.parse_args()
    try:
        if args.no_bridge and args.bridge:
            raise ValueError("--bridge and --no-bridge conflict")
        bridge_text = bridge.provider([] if args.no_bridge else args.bridge if args.bridge is not None else bridge.CURRENT)
    except ValueError as error:
        parser.error(str(error))
    if not VERSION.fullmatch(args.version) or not TOKEN.fullmatch(args.compat) or not 0 < args.sequence < 2**64:
        parser.error("invalid version, compatibility or sequence")
    extras = []
    for item in args.component:
        name, _, path = item.partition("=")
        if not NAME.fullmatch(name) or name in COMPONENTS_V1 or not path or name in [n for n, _ in extras]:
            parser.error(f"invalid component: {item}")
        extras.append((name, Path(path)))
    if args.capture_lib:
        if "capture_lib" in [n for n, _ in extras]:
            parser.error("capture_lib given twice")
        extras.insert(0, ("capture_lib", args.capture_lib))
    if len(extras) > MAX_EXTRA:
        parser.error(f"at most {MAX_EXTRA} named components")
    paths = [args.launcher, args.gui, args.worker, args.plugin_dir / "libNbtManager.so",
             args.plugin_dir / "NbtManager.manifest", args.plugin_dir / "NbtManager.xml",
             args.plugin_dir / "NbtManager_ALL_Texts.zip", args.plugin_dir / "NbtManager_ALL_Images.zip"]
    paths += [path for _, path in extras]
    components = COMPONENTS_V1 + tuple(name for name, _ in extras)
    if args.compress == "zstd":
        magic = b"NBTRLS4\n"
    elif args.component:
        magic = b"NBTRLS3\n"
    elif args.capture_lib:
        magic = b"NBTRLS2\n"
    else:
        magic = b"NBTRLS1\n"
    try:
        with ExitStack() as stack:
            snapshots, details, total = [], [], 0
            for index, path in enumerate(paths):
                source = stack.enter_context(path.open("rb"))
                snapshot = stack.enter_context(tempfile.TemporaryFile())
                digest, size, first = hashlib.sha256(), 0, b""
                while True:
                    block = source.read(65536)
                    if not block:
                        break
                    size += len(block)
                    if size > MAX_COMPONENT or total + size > MAX_TOTAL:
                        raise ValueError("release exceeds size limit")
                    first = (first + block)[:52]
                    digest.update(block)
                    snapshot.write(block)
                if not size:
                    raise ValueError(f"empty component: {components[index]}")
                name = components[index]
                if index < 4 or name in KNOWN_ELF:
                    expected_types = (b"\x03\x00",) if index == 3 else KNOWN_ELF.get(name, (b"\x02\x00", b"\x03\x00"))
                    if len(first) < 52 or first[:7] != b"\x7fELF\x01\x01\x01" or first[18:20] != elf_machine(args.platform) or first[16:18] not in expected_types:
                        raise ValueError(f"invalid {args.platform} ELF: {components[index]}")
                total += size
                snapshots.append(snapshot)
                details.append((size, digest.hexdigest()))
            manifest = (f"version={args.version}\nsequence={args.sequence}\n"
                        f"platform={args.platform}\ncompat={args.compat}\n" + bridge_text)
            stored_sizes = [size for size, _ in details]
            if args.compress == "zstd":
                stored_sizes, stored_digest, stored_total = [], hashlib.sha256(), 0
                for index, snapshot in enumerate(snapshots):
                    stored = stack.enter_context(tempfile.TemporaryFile())
                    zstd_compress(snapshot, stored)
                    size = stored.seek(0, os.SEEK_END)
                    stored_total += size
                    if size > MAX_COMPONENT or stored_total > MAX_TOTAL:
                        raise ValueError("release exceeds size limit")
                    stored.seek(0)
                    while block := stored.read(65536):
                        stored_digest.update(block)
                    stored_sizes.append(size)
                    snapshots[index] = stored
                manifest += f"stored_sha256={stored_digest.hexdigest()}\n"
            for name, (size, digest), stored_size in zip(components, details, stored_sizes):
                manifest += f"{name}_size={size}\n{name}_sha256={digest}\n"
                if args.compress == "zstd":
                    manifest += f"{name}_stored_size={stored_size}\n"
            manifest = manifest.encode("ascii")
            if len(manifest) > 4096:
                raise ValueError("manifest exceeds 4096 bytes")
            header = struct.pack(">8sII", magic, len(manifest), 384)
            signature = subprocess.run(["openssl", "dgst", "-sha256", "-sign", os.fspath(args.key)],
                                       input=header + manifest, capture_output=True, check=False)
            if signature.returncode or len(signature.stdout) != 384:
                raise ValueError("signing failed; provide an RSA-3072 private key")
            created = False
            try:
                with args.output.open("xb") as output:
                    created = True
                    output.write(header + manifest + signature.stdout)
                    for snapshot in snapshots:
                        snapshot.seek(0)
                        while block := snapshot.read(65536):
                            output.write(block)
                    output.flush()
                    os.fsync(output.fileno())
            except BaseException:
                if created:
                    args.output.unlink(missing_ok=True)
                raise
    except (OSError, ValueError) as error:
        parser.exit(1, f"release packaging failed: {error}\n")


if __name__ == "__main__":
    main()
