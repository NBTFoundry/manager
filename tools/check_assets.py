#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Checks the asset archive of an application's build before anything of it is
unpacked, then unpacks it (PROTOCOL.md "Assets").

    check_assets.py ARCHIVE --extract NEW_FOLDER [--summary FILE --title TEXT]

The archive comes from a build that ran someone else's code, and the release's
sign job (.github/workflows/app-release.yml) unpacks it beside the signing key.
So the whole archive is read first, by the car's own rules (src/package/
tar_header.cpp) and tools/package.py's limits: an uncompressed ustar archive of
at most 256 MiB, holding regular files and folders only, each path once. Only
then the files are written, from the offsets just checked: no other tar reader,
which could see the archive differently, is involved. Exits 1 with the reason."""

import argparse
import os
from pathlib import Path
import re
import stat
import sys

import package

BLOCK = 512
OCTAL = re.compile(rb" *([0-7]+)[ \0]*\Z")


def number(field):
    match = OCTAL.match(field)
    if not match:
        raise ValueError("invalid number in a header")
    return int(match.group(1), 8)


def text(field):
    value, _, rest = field.partition(b"\0")
    if rest.strip(b"\0"):
        raise ValueError("invalid name in a header")
    return value.decode("latin-1")  # any byte: package.asset_path refuses what is not ASCII


def header(block):
    """(path, folder, size, executable) of a header block. A leading "./" is
    dropped, as is a folder's closing "/"; the root folder's path is empty."""
    if number(block[148:156]) != sum(block[:148]) + sum(block[156:]) + 8 * ord(" "):
        raise ValueError("invalid header checksum")
    prefix, name = text(block[345:500]), text(block[:100])
    path = f"{prefix}/{name}" if prefix else name
    kind = block[156:157]
    if kind not in (b"0", b"\0", b"5"):
        raise ValueError(f"{path!r}: not a regular file or a folder (type {kind.decode('latin-1')!r})")
    if block[257:265] != b"ustar\x0000":
        raise ValueError(f"{path!r}: not a ustar header")
    if any(block[157:257]):
        raise ValueError(f"{path!r}: a link")
    folder, size = kind == b"5", number(block[124:136])
    if folder and size:
        raise ValueError(f"{path!r}: a folder with data")
    if folder and path in (".", "./"):
        return "", True, 0, False
    path = path.removeprefix("./")
    if folder:
        path = path.removesuffix("/")
    package.check_asset_path(path)
    return path, folder, size, bool(number(block[100:108]) & 0o100)


def read_archive(archive):
    """[(path, offset, size, executable)] of the files in the open archive, once
    all of it is found right. Every size is held against the archive's own, so
    no more than ASSETS_SIZE_MAX is ever read or written."""
    status = os.fstat(archive.fileno())
    if not stat.S_ISREG(status.st_mode):
        raise ValueError("the archive is not a regular file")
    if status.st_size > package.ASSETS_SIZE_MAX:
        raise ValueError(f"assets exceed {package.ASSETS_SIZE_MAX >> 20} MiB")
    files, folders, entries, at = {}, set(), 0, 0
    while True:
        block = archive.read(BLOCK)
        if len(block) != BLOCK:
            raise ValueError("the archive is cut short")
        at += BLOCK
        if not any(block):
            break
        entries += 1
        if entries > package.ASSETS_MAX:
            raise ValueError(f"more than {package.ASSETS_MAX} files and folders")
        path, folder, size, executable = header(block)
        if path in files or path in folders:
            raise ValueError(f"{path!r}: twice in the archive")
        if folder:
            folders.add(path)
            continue
        if size > status.st_size - at:
            raise ValueError(f"{path!r}: the archive is cut short")
        files[path] = (at, size, executable)
        at = archive.seek(at + -(-size // BLOCK) * BLOCK)
    if status.st_size - at < BLOCK or status.st_size % BLOCK:
        raise ValueError("the archive is cut short")
    while rest := archive.read(65536):
        if any(rest):
            raise ValueError("data after the archive's end")
    if not files:
        raise ValueError("no files in the assets folder")
    package.check_asset_folders(files, folders)
    return [(path, *files[path]) for path in sorted(files)]


def extract(archive, files, folder):
    """Writes the files of read_archive() into `folder`, which must be new."""
    folder.mkdir()
    for path, offset, size, executable in files:
        target = folder / path
        target.parent.mkdir(parents=True, exist_ok=True)
        archive.seek(offset)
        with target.open("xb") as output:
            while size:
                data = archive.read(min(size, 65536))
                if not data:
                    raise ValueError(f"{path!r}: the archive is cut short")
                output.write(data)
                size -= len(data)
            os.fchmod(output.fileno(), 0o755 if executable else 0o644)


def size_text(size):
    return f"{size / (1 << 20):.1f} MiB" if size >= 1 << 20 else f"{size / 1024:.1f} KiB"


def summary(title, files):
    """Markdown for the review: count, size and the largest files. The checked
    paths hold no character that markdown reads inside a code span."""
    largest = sorted(files, key=lambda item: (-item[2], item[0]))[:20]
    lines = [f"### {title}", "", f"{len(files)} files, {size_text(sum(item[2] for item in files))}", "",
             "| Largest files | Size |", "| --- | --- |"]
    lines += [f"| `{path}`{' (executable)' if executable else ''} | {size_text(size)} |"
              for path, _, size, executable in largest]
    return "\n".join(lines) + "\n\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("archive", type=Path)
    parser.add_argument("--extract", type=Path, required=True, metavar="NEW_FOLDER")
    parser.add_argument("--summary", type=Path, help="append the file count and size here, as markdown")
    parser.add_argument("--title", default="Assets")
    args = parser.parse_args()
    try:
        # Never through a link, nor waiting on a pipe put in the archive's place.
        with open(os.open(args.archive, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK), "rb") as archive:
            files = read_archive(archive)
            extract(archive, files, args.extract)
    except (OSError, ValueError) as error:
        print(f"::error::assets: {error}", file=sys.stderr)
        return 1
    print(f"assets: {len(files)} files, {sum(item[2] for item in files)} bytes")
    if args.summary:
        with args.summary.open("a", encoding="utf-8") as output:
            output.write(summary(args.title, files))
    return 0


if __name__ == "__main__":
    sys.exit(main())
