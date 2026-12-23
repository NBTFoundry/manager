#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Create an NBT Manager signed package: NBTMGR2, the executable zstd
compressed (the default) and, with --assets, the files of a folder as a
.tar.zst installed next to it (PROTOCOL.md "Assets"); or NBTMGR1, the
executable alone, with --compress none."""

import argparse
import bridge
import hashlib
import presentation
import os
from pathlib import Path
import re
import secrets
import shutil
import struct
import subprocess
import sys
import tarfile
import tempfile

MAX_PAYLOAD = 64 * 1024 * 1024
# Each head unit's `platform=`, with the QNX_CPU building for it (EntryNav2: linux.mk)
# and its programs' ELF machine, EM_ARM or EM_386, and flags, the hard-float bit
# (include/nbt/platform/unit.hpp).
PLATFORMS = {"qnx6.5-armv7le": ("armle-v7", 40, 0), "qnx6.5-x86": ("x86", 3, 0),
             "linux3.12-armv7hf": ("linux", 40, 0x400)}
PLATFORM = "qnx6.5-armv7le"  # NBT Evo
# zstd as the car decompresses it (PROTOCOL.md "Compressed packages"): one
# frame, its window at most 8 MiB (NBT_ZSTD_WINDOW_LOG_MAX), the same bytes
# for the same input.
ZSTD_ARGS = ("-19", "--zstd=wlog=23", "--single-thread", "--no-progress", "-q", "-c")


def platform_of(cpu):
    """The platform QNX_CPU `cpu` (armle-v7 or x86) builds for."""
    return next(name for name, (target, *_) in PLATFORMS.items() if target == cpu)


def elf_machine(platform):
    """e_machine of the platform's programs, as an ELF header holds it."""
    return struct.pack("<H", PLATFORMS[platform][1])


def elf_of(platform, first, payload=False):
    """Whether an ELF32's first 52 bytes name a program of the platform; `payload`:
    one nbt-runner runs, soft-float on every ARM unit."""
    flags = 0 if payload else PLATFORMS[platform][2]
    return (len(first) >= 52 and first[:7] == b"\x7fELF\x01\x01\x01" and
            first[18:20] == elf_machine(platform) and
            struct.unpack_from("<I", first, 36)[0] & flags == flags)


def zstd_compress(source, output):
    """Compresses the open file `source` into the open file `output`."""
    program = shutil.which("zstd")
    if not program:
        raise ValueError("the zstd program is missing: install zstd, or use --compress none")
    source.seek(0)
    result = subprocess.run([program, *ZSTD_ARGS], stdin=source, stdout=output,
                            stderr=subprocess.PIPE, check=False)
    if result.returncode:
        raise ValueError("zstd failed: " + result.stderr.decode("utf-8", "replace").strip())
    output.flush()
TOKEN = re.compile(r"[a-z0-9_.-]{1,48}\Z")
APP_TOKEN = re.compile(r"[a-z0-9_-]{1,48}\Z")
VERSION = re.compile(r"[A-Za-z0-9_.-]{1,48}\Z")
SETTING_KEY = re.compile(r"[a-z][a-z0-9_]{0,15}\Z")
SETTING_LABEL = re.compile(r"[ -{}~]{1,24}\Z")
SETTING_CHOICE = re.compile(r"[a-z0-9_-]{1,12}\Z")
# Information for people (PROTOCOL.md, "Package information"): printable ASCII.
PROPERTY_LABEL = re.compile(r"[ -{}~]{1,24}\Z")
PROPERTY_VALUE = re.compile(r"[ -{}~]{1,64}\Z")
TEXT_LINE = re.compile(r"[ -~]{0,120}\Z")
# Asset files (PROTOCOL.md "Assets"), as the car checks them.
ASSET_NAME = re.compile(r"[A-Za-z0-9_+-][A-Za-z0-9._+-]{0,63}\Z")
ASSETS_MAX = 4096
ASSETS_SIZE_MAX = 256 * 1024 * 1024
ASSET_PATH_MAX = 160
ASSET_DEPTH_MAX = 8


def check_asset_path(path):
    """Refuses a path the car would (PROTOCOL.md "Assets")."""
    parts = path.split("/")
    if (len(path) > ASSET_PATH_MAX or len(parts) > ASSET_DEPTH_MAX or
            not all(ASSET_NAME.fullmatch(part) for part in parts)):
        raise ValueError(f"{path!r}: asset paths are at most {ASSET_DEPTH_MAX} names of "
                         "1-64 characters A-Z a-z 0-9 . _ + -, none starting with a dot, "
                         f"{ASSET_PATH_MAX} characters in all")


def check_asset_folders(files, folders=()):
    """Refuses a file path that another path needs as a folder."""
    needed = {"/".join(p.split("/")[:i]) for p in (*files, *folders) for i in range(1, p.count("/") + 1)}
    clash = needed.intersection(files)
    if clash:
        raise ValueError(f"{sorted(clash)[0]}: a file where another needs a folder")


def asset_files(folders):
    """(path in the package, source file, executable) for each file under the
    folders, sorted by path; a folder's own name is not part of the paths."""
    found = {}
    for folder in folders:
        if not folder.is_dir():
            raise ValueError(f"{folder}: not a folder")
        for directory, subdirectories, names in os.walk(folder):
            subdirectories.sort()
            for name in subdirectories:
                if Path(directory, name).is_symlink():
                    raise ValueError(f"{Path(directory, name)}: a link, not a folder")
            for name in names:
                source = Path(directory, name)
                path = source.relative_to(folder).as_posix()
                check_asset_path(path)
                if source.is_symlink() or not source.is_file():
                    raise ValueError(f"{path}: not a regular file")
                if path in found:
                    raise ValueError(f"{path}: in two asset folders")
                found[path] = (source, bool(source.stat().st_mode & 0o100))
    paths = sorted(found)
    check_asset_folders(paths)
    if not paths or len(paths) > ASSETS_MAX:
        raise ValueError(f"--assets: 1 to {ASSETS_MAX} files")
    return [(path, *found[path]) for path in paths]


def append_assets(files, stored):
    """Appends the files as a ustar archive in one zstd frame to `stored`
    (after the executable's frame): the same bytes for the same files (sorted,
    owner and time zero, mode 0755 or 0644). Returns the manifest lines that
    describe it."""
    if sum(source.stat().st_size for _, source, _ in files) > ASSETS_SIZE_MAX:
        raise ValueError("assets exceed 256 MiB")
    with tempfile.TemporaryFile() as archive:
        with tarfile.open(fileobj=archive, mode="w", format=tarfile.USTAR_FORMAT) as tar:
            for path, source, executable in files:
                info = tarfile.TarInfo(path)
                info.size = source.stat().st_size
                info.mode = 0o755 if executable else 0o644
                with source.open("rb") as data:
                    tar.addfile(info, data)
        size = archive.seek(0, os.SEEK_END)
        if size > ASSETS_SIZE_MAX:
            raise ValueError("assets exceed 256 MiB")
        archive.seek(0)
        digest = hashlib.sha256()
        while block := archive.read(65536):
            digest.update(block)
        executable_stored = stored.seek(0, os.SEEK_END)
        zstd_compress(archive, stored)
    return (f"executable_stored={executable_stored}\nassets_size={size}\n"
            f"assets_sha256={digest.hexdigest()}\n")


def file_argument(line):
    """One argument per line of an @file; blank lines and # comments are skipped.
    The description of someone else's application is read beside the signing
    key: it names no folder to package (the release passes the one it
    checked) and no other file of arguments."""
    if line.startswith("@") or line.split("=")[0] == "--assets":
        sys.exit(f"package.py: {line!r}: not in a package description; give --assets on the command line")
    return [] if not line.strip() or line.lstrip().startswith("#") else [line]


NOTE_READ = 65536


def nbt_note(data, platform=PLATFORM):
    """(abi_major, abi_minor, mode) of the SDK's NBT ABI note in an ELF32 image
    of the platform, the mode matching the ELF type (a module ET_DYN, a guest
    ET_EXEC), or None: the SDK's rules (tools/nbt_elf.py, src/payload.c) and the
    manager's (src/package/payload_note.cpp)."""
    if (len(data) < 52 or data[:4] != b"\x7fELF" or data[4] != 1 or data[5] != 1 or
            data[18:20] != elf_machine(platform)):
        return None
    elf_type = struct.unpack_from("<H", data, 16)[0]
    phoff, = struct.unpack_from("<I", data, 28)
    phentsize, phnum = struct.unpack_from("<HH", data, 42)
    if phentsize < 32 or not 0 < phnum <= 64 or phoff + phnum * phentsize > len(data):
        return None
    for i in range(phnum):
        p_type, p_offset, _, _, p_filesz = struct.unpack_from("<IIIII", data, phoff + i * phentsize)
        end = p_offset + p_filesz
        if p_type != 4 or end > len(data):
            continue
        pos = p_offset
        while pos + 12 <= end:
            namesz, descsz, ntype = struct.unpack_from("<III", data, pos)
            if namesz > 64 or descsz > 1024:
                break
            desc = pos + 12 + ((namesz + 3) & ~3)
            following = desc + ((descsz + 3) & ~3)
            if following > end:
                break
            if namesz == 4 and data[pos + 12:pos + 16] == b"NBT\0" and ntype == 1 and descsz >= 12:
                note = struct.unpack_from("<III", data, desc)
                return note if (note[2], elf_type) in ((1, 3), (2, 2)) else None
            pos = following
    return None


def main():
    # @FILE reads arguments from FILE, one per line: an application keeps its
    # package description (app, compatibility, bridge, settings) in one file that
    # its Makefile and its release workflow both pass.
    parser = argparse.ArgumentParser(description=__doc__, fromfile_prefix_chars="@", allow_abbrev=False)
    parser.convert_arg_line_to_args = file_argument
    parser.add_argument("--app", required=True)
    parser.add_argument("--version", required=True)
    parser.add_argument("--sequence", required=True, type=int)
    parser.add_argument("--compat", required=True)
    parser.add_argument("--key", required=True, type=Path, help="private RSA-3072 PEM key")
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--setting", action="append", default=[],
                        help="declare a setting: key|label|default|choice,choice (see src/sdk/settings.cpp)")
    parser.add_argument("--bridge", help="minimum bridge major.minor")
    parser.add_argument("--bridge-uses", default="", help="required comma-separated capabilities")
    parser.add_argument("--bridge-optional", default="", help="optional comma-separated capabilities")
    parser.add_argument("--bridge-most", default="",
                        help="MOST policy, required with capability most: rx:FB.II.FFF,tx:...,ctl:FB.II,sub:FB.II.FFF")
    parser.add_argument("--bridge-files", default="",
                        help="files policy, required with capability files: "
                             "ext,ext|largest file MiB|quota MiB[|folders=ext,ext]")
    parser.add_argument("--bridge-cds", default="",
                        help="car-data policy, required with capability car-data: name.name,name.name")
    parser.add_argument("--bridge-net", default="",
                        help="network policy, required with capability net: tcp:<port>@uap0+wfd0,...")
    parser.add_argument("--bridge-diag", default="",
                        help="diagnostics policy, required with capability diag: 12:read+codes+clear,...")
    parser.add_argument("--bridge-someip", default="",
                        help="SOME/IP policy, required with capability someip: kombi:b006:0002-0004+0009,...")
    parser.add_argument("--bridge-dsi", default="",
                        help="DSI policy, required with capability dsi: BSS_GAP.SGBluetoothGap:35.0:13+18:80000001,...")
    parser.add_argument("--bridge-tap", default="",
                        help="tap policy, required with capability tap: udp:30567@vlan73,...")
    parser.add_argument("--property", action="append", default=[],
                        help="information shown before an install: label|value (at most 8)")
    parser.add_argument("--text", action="append", default=[],
                        help="a line of text shown before an install (at most 20; empty separates paragraphs)")
    parser.add_argument("--compress", choices=("zstd", "none"), default="zstd",
                        help="zstd (NBTMGR2, NBT Manager 0.20 and later) or none (NBTMGR1, every manager)")
    parser.add_argument("--assets", action="append", default=[], type=Path,
                        help="a folder whose files install next to the executable, in NBT_ASSETS_DIR "
                             "(NBTMGR2, NBT Manager 0.20.1 and later); may be given more than once")
    parser.add_argument("--platform", choices=sorted(PLATFORMS), default=PLATFORM,
                        help="the head unit: qnx6.5-armv7le (NBT Evo, the default) or qnx6.5-x86 (the original NBT)")
    parser.add_argument("--icon", type=Path, help="256x256 RGBA PNG, installed as nbt/icon.png")
    parser.add_argument("--name", help="friendly app name, installed as nbt/name.txt (1-64 ASCII characters)")
    parser.add_argument("executable", type=Path)
    args = parser.parse_args()
    # Icon paths in an @file are relative to that file's repository, as in local Makefiles.
    description = next((Path(arg[1:]) for arg in sys.argv[1:] if arg.startswith("@")), None)
    if args.icon and not args.icon.is_absolute() and description:
        args.icon = description.parent.parent / args.icon
    if not APP_TOKEN.fullmatch(args.app) or not TOKEN.fullmatch(args.compat):
        parser.error("app and compatibility must be lowercase tokens (maximum 48 characters)")
    if not VERSION.fullmatch(args.version) or not 0 < args.sequence < 2**64:
        parser.error("invalid version or release sequence")
    try:
        bridge_text = bridge.requirement(args.bridge, args.bridge_uses, args.bridge_optional, args.bridge_most,
                                         args.bridge_files, args.bridge_cds, args.bridge_net,
                                         args.bridge_diag, args.bridge_someip, args.bridge_dsi,
                                         args.bridge_tap)
    except ValueError as error:
        parser.error(str(error))
    keys = set()
    if len(args.setting) > 12:
        parser.error("at most 12 settings")
    for setting in args.setting:
        parts = setting.split("|")
        choices = parts[3].split(",") if len(parts) == 4 else []
        if (len(parts) != 4 or not SETTING_KEY.fullmatch(parts[0]) or parts[0] in keys or
                not SETTING_LABEL.fullmatch(parts[1]) or parts[1] != parts[1].strip() or
                not 1 <= len(choices) <= 6 or len(set(choices)) != len(choices) or
                not all(SETTING_CHOICE.fullmatch(c) for c in choices) or parts[2] not in choices):
            parser.error(f"invalid setting: {setting}")
        keys.add(parts[0])
    if len(args.property) > 8:
        parser.error("at most 8 properties")
    for prop in args.property:
        label, bar, value = prop.partition("|")
        if (not bar or not PROPERTY_LABEL.fullmatch(label) or not PROPERTY_VALUE.fullmatch(value) or
                label != label.strip() or value != value.strip()):
            parser.error(f"invalid property: {prop}")
    if len(args.text) > 20 or not all(TEXT_LINE.fullmatch(line) for line in args.text):
        parser.error("text: at most 20 lines of at most 120 printable ASCII characters")
    if args.output.exists():
        parser.error("output already exists")
    if (args.assets or args.icon or args.name) and args.compress != "zstd":
        parser.error("--assets needs --compress zstd (NBTMGR2)")
    try:
        assets = asset_files(args.assets) if args.assets else []
        assets = presentation.assets(assets, args.icon, args.name)
    except (OSError, ValueError) as error:
        parser.error(str(error))

    # Snapshot the source once: the digest and emitted payload must describe the same bytes.
    with tempfile.TemporaryFile() as payload, tempfile.TemporaryFile() as compressed, \
            args.executable.open("rb") as source:
        digest = hashlib.sha256()
        size = 0
        first = b""
        head = b""  # notes sit near the start
        while True:
            block = source.read(65536)
            if not block:
                break
            size += len(block)
            if size > MAX_PAYLOAD:
                parser.error("executable exceeds 64 MiB")
            if len(first) < 52:
                first = (first + block)[:52]
            if len(head) < NOTE_READ:
                head = (head + block)[:NOTE_READ]
            digest.update(block)
            payload.write(block)
        # Built without the QNX SDP: only a manager with the runner runs it.
        runner = "runner" in (args.bridge_uses or "").split(",")
        if (not elf_of(args.platform, first, runner) or
                first[16:18] not in (b"\x02\x00", b"\x03\x00")):
            parser.error("executable must be a 32-bit little-endian %s ELF" %
                         {"qnx6.5-x86": "x86", "linux3.12-armv7hf": "hard-float ARM"}.get(
                             args.platform, "ARM"))
        note = nbt_note(head, args.platform)
        if note and not runner:
            parser.error("the payload carries the NBT ABI note (a %s): declare --bridge 1.7 --bridge-uses runner"
                         % ("module" if note[2] == 1 else "guest"))
        if runner and not note:
            parser.error("runner declared, but the payload has no NBT ABI note (build it as a module or guest)")
        stored, magic, stored_text = payload, b"NBTMGR1\n", ""
        if args.compress == "zstd":
            stored = compressed
            try:
                zstd_compress(payload, stored)
            except ValueError as error:
                parser.error(str(error))
            stored_size = stored.seek(0, os.SEEK_END)
            if not 0 < stored_size <= MAX_PAYLOAD:
                parser.error("compressed executable exceeds 64 MiB")
            assets_text = ""
            if assets:
                try:
                    assets_text = append_assets(assets, stored)
                except (OSError, ValueError) as error:
                    parser.error(str(error))
                stored_size = stored.seek(0, os.SEEK_END)
                if stored_size > MAX_PAYLOAD:
                    parser.error("compressed executable and assets exceed 64 MiB")
            stored.seek(0)
            stored_digest = hashlib.sha256()
            while block := stored.read(65536):
                stored_digest.update(block)
            magic = b"NBTMGR2\n"
            stored_text = (f"stored_size={stored_size}\nstored_sha256={stored_digest.hexdigest()}\n" +
                           assets_text)
        else:
            stored_size = size
        manifest = (f"app={args.app}\npackage={secrets.token_hex(16)}\n"
                    f"version={args.version}\nsequence={args.sequence}\n"
                    f"platform={args.platform}\ncompat={args.compat}\n"
                    f"size={size}\nsha256={digest.hexdigest()}\n" + stored_text + bridge_text +
                    "".join(f"setting={setting}\n" for setting in args.setting) +
                    "".join(f"property={prop}\n" for prop in args.property) +
                    "".join(f"text={line}\n" for line in args.text)).encode("ascii")
        if len(manifest) > 2048:
            parser.error("manifest exceeds 2048 bytes")
        header = struct.pack(">8sIIQ", magic, len(manifest), 384, stored_size)
        signed = subprocess.run(["openssl", "dgst", "-sha256", "-sign", os.fspath(args.key)],
                                input=header + manifest, stdout=subprocess.PIPE,
                                stderr=subprocess.PIPE, check=False)
        if signed.returncode or len(signed.stdout) != 384:
            parser.error("signing failed; provide an RSA-3072 private key")
        created = False
        try:
            with args.output.open("xb") as output:
                created = True
                output.write(header + manifest + signed.stdout)
                stored.seek(0)
                while True:
                    block = stored.read(65536)
                    if not block:
                        break
                    output.write(block)
                output.flush()
                os.fsync(output.fileno())
        except BaseException:
            if created:
                args.output.unlink(missing_ok=True)
            raise


if __name__ == "__main__":
    main()
