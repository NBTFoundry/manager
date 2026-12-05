# SPDX-License-Identifier: MPL-2.0
"""App-owned presentation assets included in the signed asset archive."""
import atexit
import binascii
from pathlib import Path
import struct
import tempfile
import zlib

ICON_MAX = 128 * 1024
# Keep temporary name files alive until packaging has consumed their bytes.
_names = []


def png(data):
    """Validate the bounded runtime format, including CRCs and the zlib stream."""
    if not 57 <= len(data) <= ICON_MAX or data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("icon: a PNG of at most 128 KiB is required")
    at, compressed, ended, chunks = 8, bytearray(), False, []
    while at + 12 <= len(data):
        size, kind = struct.unpack_from(">I4s", data, at)
        end = at + 12 + size
        if end > len(data) or ended:
            raise ValueError("icon: invalid PNG structure")
        body = data[at + 8:at + 8 + size]
        crc, = struct.unpack_from(">I", data, end - 4)
        if binascii.crc32(kind + body) & 0xffffffff != crc:
            raise ValueError("icon: invalid PNG checksum")
        if kind == b"IHDR":
            if chunks or body != struct.pack(">IIBBBBB", 256, 256, 8, 6, 0, 0, 0):
                raise ValueError("icon: use a non-interlaced 256x256 8-bit RGBA PNG")
        elif kind == b"IDAT":
            if not chunks or (b"IDAT" in chunks and chunks[-1] != b"IDAT"):
                raise ValueError("icon: invalid PNG data order")
            compressed.extend(body)
        elif kind == b"IEND":
            ended = size == 0 and b"IDAT" in chunks
            if not ended:
                raise ValueError("icon: invalid PNG end")
        elif kind not in (b"sRGB", b"gAMA", b"pHYs"):
            raise ValueError("icon: unsupported PNG chunk; export a plain RGBA PNG")
        chunks.append(kind)
        at = end
    if not ended or at != len(data):
        raise ValueError("icon: truncated PNG")
    decoder = zlib.decompressobj()
    try:
        raw = decoder.decompress(compressed, 256 * 1025 + 1)
    except zlib.error as error:
        raise ValueError("icon: invalid PNG compression") from error
    if (len(raw) != 256 * 1025 or not decoder.eof or decoder.unused_data or
            decoder.unconsumed_tail or any(raw[i] > 4 for i in range(0, len(raw), 1025))):
        raise ValueError("icon: invalid or oversized PNG pixels")
    return data


def assets(files, icon, name):
    extra = []
    if icon:
        if icon.is_symlink() or not icon.is_file() or icon.stat().st_size > ICON_MAX:
            raise ValueError("icon: expected a regular PNG file of at most 128 KiB")
        png(icon.read_bytes())
        extra.append(("nbt/icon.png", icon, False))
    if name is not None:
        if (not 1 <= len(name) <= 64 or name.strip() != name or
                any(ord(c) < 32 or ord(c) > 126 for c in name)):
            raise ValueError("name: use 1-64 printable ASCII characters without outer spaces")
        temp = tempfile.NamedTemporaryFile(prefix="nbt-name-", delete=True)
        temp.write((name + "\n").encode("ascii"))
        temp.flush()
        _names.append(temp)
        atexit.register(temp.close)
        extra.append(("nbt/name.txt", Path(temp.name), False))
    paths = {path for path, _, _ in files}
    if paths.intersection(path for path, _, _ in extra):
        raise ValueError("presentation path already supplied by --assets")
    if len(files) + len(extra) > 4096:
        raise ValueError("too many asset files")
    combined = files + extra
    paths = {path for path, _, _ in combined}
    if any("/".join(path.split("/")[:i]) in paths for path in paths
           for i in range(1, len(path.split("/")))):
        raise ValueError("a presentation path collides with an asset file")
    return sorted(combined, key=lambda item: (not item[0].startswith("nbt/"), item[0]))
