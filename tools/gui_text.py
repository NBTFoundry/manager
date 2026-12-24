#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""The manager GUI's text catalogs (src/gui/text/<code>.txt) and the C++ they
become: include/nbt/gui/text_id.hpp and src/gui/text_tables.cpp, written by
the SDK's tools/ui_text.py (its docs/ui.md, "Texts"; NBT_SDK_DIR, ../sdk by
default).

    python3 tools/gui_text.py           # write the generated files
    python3 tools/gui_text.py --check   # fail when they are not up to date

A catalog has one `key = text` line per text; `#` starts a comment line.
en.txt defines the keys and their order; every other catalog has exactly the
same keys. Texts take `{1}` and `{2}`, replaced by strings at run time
(nbt::ui::textf); a translation has the same placeholders as English, in any
order. After changing a Chinese, Japanese or Korean text, regenerate the fonts too
(tools/make_fonts.py): they hold only the characters the catalogs use.
"""

import importlib.util
import os
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parent.parent
SDK = Path(os.environ.get("NBT_SDK_DIR") or ROOT.parent / "sdk").resolve()
GENERATOR = SDK / "tools" / "ui_text.py"
CATALOGS = ROOT / "src" / "gui" / "text"
ARGS = ["--all", "--catalog", "src/gui/text", "--header", "include/nbt/gui/text_id.hpp",
        "--source", "src/gui/text_tables.cpp", "--include", "nbt/gui/text_id.hpp",
        "--namespace", "nbt::gui", "--guard", "NBT_GUI_TEXT_ID_HPP"]


def _generator():
    spec = importlib.util.spec_from_file_location("ui_text", GENERATOR)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


ui_text = _generator()
# The order of nbt::model::Language (include/nbt/model/language.hpp).
LANGUAGES = ui_text.LANGUAGES
CatalogError = ui_text.CatalogError


def load():
    """{code: {key: text}} and the keys in English order; checks every catalog."""
    catalogs, keys, _ = ui_text.load(CATALOGS, every=True)
    return catalogs, keys


def main():
    return subprocess.call([sys.executable, str(GENERATOR), *ARGS, *sys.argv[1:]], cwd=ROOT)


if __name__ == "__main__":
    sys.exit(main())
