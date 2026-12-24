#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Build small, reproducible resource databases for the PluginApp."""
import argparse
import re
import zipfile
from pathlib import Path

ASSETS = Path(__file__).resolve().parent / "assets"


LANGUAGES = {
    "de": "Deutsch", "en-UK": "English (UK)", "en-US": "English (US)",
    "es-ES": "Espanol", "es-US": "Espanol (US)", "fr-FR": "Francais",
    "fr-CA": "Francais (CA)", "it": "Italiano", "pt": "Portugues", "ru": "Russian",
}

# Texts 2-4, the App shortcut entries (NbtManager.xml), as the manager's
# settings page names them (src/gui/text, app_shortcut).
SHORTCUT = {
    "de": "App-Kurzbefehl", "en-UK": "App shortcut", "en-US": "App shortcut",
    "es-ES": "Acceso directo", "es-US": "Acceso directo", "fr-FR": "Raccourci appli",
    "fr-CA": "Raccourci appli", "it": "Scorciatoia app", "pt": "Atalho de app",
    "ru": "App shortcut",  # as NBT-AAD's Russian entries: English (Cyrillic not car-tested)
}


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


# The original NBT (HU_NBT, docs/original-nbt.md) has no Custom entries: a plugin's entries go
# at the end of the menu its named applicationType picks. Its loader opens the manifest's <file>
# as written, where Evo's adds "lib" and ".so".
ORIGINAL_NBT_TYPE = "Multimedia"
CUSTOM_ONLY = ("entryButtonFocusID", "insertAfterFocusID", "insertStateID")
# The native state of the list holding that type's entries, where event 51 returns iDrive
# when the manager closes: each unit's HMI generation rules give it per applicationType
# (docs/controller-input.md). Evo's is 20, the file's value.
EVO_LIST_STATE = "20"
ORIGINAL_NBT_LIST_STATE = "617"


# The NBT's iDrive refuses a focusEvent after ten uses ("FocusEvent counter > 10",
# docs/original-nbt.md) until it restarts, each id with a count of its own: 50, 51 and 52 are
# declared FOCUS_TURNS times, FOCUS_TURN_STEP apart, and the plugin uses them in turn
# (kFocusTurns, plugin/focus_events.hpp).
FOCUS_TURNS = 100
FOCUS_TURN_STEP = 100


def focus_turns(text):
    """The events 50, 51 and 52 once per turn."""
    def turns(match):
        return "".join(match.group(0).replace(f'id="{match.group(1)}"',
                                              f'id="{int(match.group(1)) + turn * FOCUS_TURN_STEP}"')
                       for turn in range(FOCUS_TURNS))
    text, count = re.subn(r'^ *<focusEvent id="(5[012])" [^>]*/>\n', turns, text, flags=re.M)
    if count != 3:
        raise SystemExit("NbtManager.xml: expected the focus events 50, 51 and 52")
    return text


def hold_states_first(text):
    """The App Manager's hold states 15 and 14 before its preview state 10. From the list holding
    the entry, the original NBT's iDrive opens a pluginApp's first declared state and that state's
    children only: with state 10 first, events 52 and 50 returned and iDrive stayed on the list,
    its knob with it (HU_NBT_M15392A in the emulator, docs/original-nbt.md)."""
    preview = re.search(r'^ *<hmiState id="10" .*?</hmiState>\n', text, re.S | re.M)
    after = re.search(r'^ *<hmiState id="14" .*?</hmiState>\n', text, re.S | re.M)
    if not preview or not after or after.start() < preview.end():
        raise SystemExit("NbtManager.xml: expected the preview state 10 before the hold states")
    return (text[:preview.start()] + text[preview.end():after.end()] + preview.group(0) +
            text[after.end():])


def original_nbt_xml(text):
    """NbtManager.xml for the original NBT: each pluginApp's Custom placement replaced, the
    list iDrive returns to, the hold states first, and the focus events once per turn."""
    def entry(match):
        tag = match.group(0).replace('applicationType="Custom"',
                                     f'applicationType="{ORIGINAL_NBT_TYPE}"')
        for name in CUSTOM_ONLY:
            tag = re.sub(rf' {name}="[^"]*"', "", tag)
        return tag
    native = f'modelType="NativeStateID" value="{EVO_LIST_STATE}"'
    if text.count(native) != 1:
        raise SystemExit("NbtManager.xml: expected one NativeStateID model of the entry's list")
    text = text.replace(native, f'modelType="NativeStateID" value="{ORIGINAL_NBT_LIST_STATE}"')
    return re.sub(r"<pluginApp [^>]*>", entry, focus_turns(hold_states_first(text)))


def original_nbt_manifest(text):
    """NbtManager.manifest for the original NBT: the library's full file name."""
    return text.replace("<file>{pluginDir}/NbtManager</file>",
                        "<file>{pluginDir}/libNbtManager.so</file>")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("output", type=Path)
    parser.add_argument("--original-nbt", action="store_true",
                        help="also write NbtManager.xml and .manifest for the original NBT (x86)")
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    if args.original_nbt:
        here = Path(__file__).resolve().parent
        xml = (here / "NbtManager.xml").read_text(encoding="utf-8")
        (args.output / "NbtManager.xml").write_text(original_nbt_xml(xml), encoding="utf-8")
        manifest = (here / "NbtManager.manifest").read_text(encoding="utf-8")
        (args.output / "NbtManager.manifest").write_text(original_nbt_manifest(manifest),
                                                         encoding="utf-8")
    with zipfile.ZipFile(args.output / "NbtManager_ALL_Texts.zip", "w") as archive:
        for lang, name in LANGUAGES.items():
            shortcuts = "".join(f"{1 + n}={SHORTCUT[lang]} {n}\n" for n in (1, 2, 3))
            write_entry(archive, lang + ".txt",
                        ("100000=" + name + "\n1=App Manager\n" + shortcuts).encode())
    with zipfile.ZipFile(args.output / "NbtManager_ALL_Images.zip", "w") as archive:
        write_entry(archive, "55001.png", icon("55001.png"))
        write_entry(archive, "55002.png", icon("55002.png"))


if __name__ == "__main__":
    main()
