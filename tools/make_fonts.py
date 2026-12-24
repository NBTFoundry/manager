#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Generates the manager GUI's fonts, src/gui/fonts/nbt_font*.c, and their
manifest, src/gui/fonts/glyphs.json, with the SDK's tools/make_ui_fonts.py
(NBT_SDK_DIR, ../sdk by default; its docs/ui.md, "Fonts"): the font set
nbt_font, for the characters of the SDK kit's texts and the manager's
(src/gui/text), with the Chinese, Japanese and Korean names of those languages in the
Latin fonts for the Language list. It is also the kit's own set
(nbt_ui_fonts, --kit-set): the GUI links it instead of libnbt-ui-fonts.

    python3 tools/make_fonts.py --montserrat Montserrat-Medium.ttf \\
        --cjk /usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc
    python3 tools/make_fonts.py --check   # the fonts have every character

Montserrat-Medium.ttf 9.000: https://github.com/JulietaUla/Montserrat
(fonts/ttf). NotoSansCJK-Regular.ttc 2.004:
https://github.com/notofonts/noto-cjk (Sans/OTC), or a distribution's
fonts-noto-cjk. Regenerate after changing a Chinese, Japanese or Korean text:
tests/test_gui_text.py fails until the fonts have every character the
catalogs use.
"""

import argparse
import os
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parent.parent
SDK = Path(os.environ.get("NBT_SDK_DIR") or ROOT.parent / "sdk").resolve()
# The language names the Language list shows in every language (nbt/model/language.hpp).
NAMES = "简体中文日本語한국어繁體（台灣）"


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--montserrat", type=Path, help="Montserrat-Medium.ttf")
    parser.add_argument("--cjk", type=Path, help="NotoSansCJK-Regular.ttc")
    parser.add_argument("--check", action="store_true", help="only check the fonts have every character")
    args = parser.parse_args()
    command = [sys.executable, str(SDK / "tools" / "make_ui_fonts.py"),
               "--catalog", "src/gui/text", "--out", "src/gui/fonts"]
    if args.check:
        command.append("--check")
    else:
        if not args.montserrat or not args.cjk:
            parser.error("--montserrat and --cjk are needed")
        command += ["--montserrat", str(args.montserrat.resolve()), "--cjk", str(args.cjk.resolve()),
                    "--latin-symbols", NAMES, "--prefix", "nbt_font", "--kit-set"]
    return subprocess.call(command, cwd=ROOT)


if __name__ == "__main__":
    sys.exit(main())
