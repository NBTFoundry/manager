#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Build the PluginApp's image database. Its text database is written by
build/plugin-texts (tools/plugin_texts.cpp), the code the manager renames the
App shortcut entries with (make plugin-resources)."""
import argparse
import zipfile
from pathlib import Path

ASSETS = Path(__file__).resolve().parent / "assets"


def icon(name):
    """The menu icon: the NBTFoundry mark in one colour on transparent, 8-bit
    RGBA (rendered from the brand kit; plugin/assets/55001.png is 63x54,
    55002.png 549x484)."""
    return (ASSETS / name).read_bytes()


def write_entry(archive, name, data):
    info = zipfile.ZipInfo(name, (1980, 1, 1, 0, 0, 0))
    info.compress_type = zipfile.ZIP_DEFLATED
    info.external_attr = 0o100644 << 16
    archive.writestr(info, data)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(args.output / "NbtManager_ALL_Images.zip", "w") as archive:
        write_entry(archive, "55001.png", icon("55001.png"))
        write_entry(archive, "55002.png", icon("55002.png"))


if __name__ == "__main__":
    main()
