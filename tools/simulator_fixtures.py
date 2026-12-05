# SPDX-License-Identifier: MPL-2.0
"""Private simulator storage from app-owned artwork, never linked into the Manager."""
from pathlib import Path
import json
import tempfile


def create(digest, upload="media-player"):
    temp = tempfile.TemporaryDirectory(prefix="nbt-sim-icons-")
    root = Path(temp.name)
    workspace = Path(__file__).resolve().parents[2]
    catalog = json.loads((workspace / "NBTFoundry.github.io/apps.json").read_text())
    for folder in ("manager", "state/manager"):
        (root / folder).mkdir(parents=True, mode=0o700)
    entries = {app["id"]: app for app in catalog["apps"]}
    for app in entries.values():
        if app["id"] == "manager":
            continue
        assets = root / "apps" / app["id"] / "assets/nbt"
        state = root / "state" / app["id"]
        assets.mkdir(parents=True)
        state.mkdir(parents=True)
        icon = workspace / app["repo"].split("/")[1] / "release/icon.png"
        if icon.is_file():
            (assets / "icon.png").write_bytes(icon.read_bytes())
        (assets / "name.txt").write_text(app["name"] + "\n")
        (state / "installed").write_text("NBTSTATE1\nsequence=00000000000000000001\nhighwater=00000000000000000001\nversion=v1\nsha256=" + "0" * 64 + "\n")
    app = entries.get(upload)
    if app:
        icon = workspace / app["repo"].split("/")[1] / "release/icon.png"
        name = app["name"].encode("ascii").ljust(65, b"\0")
        (root / "state/manager/presentation").write_bytes(b"NBTPRES1" + bytes.fromhex(digest) + name + (icon.read_bytes() if icon.is_file() else b""))
    for path in root.rglob("*"):
        path.chmod(0o700 if path.is_dir() else 0o600)
    return temp
