# SPDX-License-Identifier: MPL-2.0
import io
import os
import re
import struct
import subprocess
import tempfile
import unittest
import xml.etree.ElementTree as ET
import zipfile
from pathlib import Path


ROOT = Path(__file__).resolve().parent.parent
BUILD = Path(os.environ.get("NBT_BUILD_DIR", ROOT / "build"))
TEXTS = BUILD / "plugin-texts"


def texts(*apps):
    """The text database as plugin-texts writes it, each language's lines."""
    with tempfile.TemporaryDirectory() as directory:
        path = Path(directory) / "texts.zip"
        subprocess.run([str(TEXTS), str(path), *apps], check=True)
        data = path.read_bytes()
    with zipfile.ZipFile(io.BytesIO(data)) as archive:
        return data, {name: dict(line.split("=", 1) for line in archive.read(name).decode().splitlines())
                      for name in archive.namelist()}


class PluginResourcesTest(unittest.TestCase):
    def test_resources_match_manifest_and_menu(self):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory)
            subprocess.run(["python3", str(ROOT / "plugin/make_resources.py"), directory], check=True)
            manifest = ET.parse(ROOT / "plugin/NbtManager.manifest").getroot()
            self.assertEqual(manifest.findtext("name"), "NbtManager")
            params = manifest.find("config/parameters")
            self.assertEqual(params.findtext("DescFile"), "{pluginDir}/NbtManager.xml")
            # Each plugin has its own connector id: 17 ActiveSeating, 200 SecurityMenu
            # (firmware), 210 NBT-AAD. Sharing 210 broke Android Auto (dev20, dev22).
            connector = manifest.find("config/dependencies/pluginAppConnector")
            self.assertEqual(connector.findtext("type"), "Etch")
            self.assertEqual(connector.findtext("id"), "220")
            menu = ET.parse(ROOT / "plugin/NbtManager.xml").getroot().find("pluginApp")
            action = menu.find("entryButton").get("action")
            self.assertIsNotNone(menu.find("actions/raAction[@id='%s']" % action))
            text_ids = {e.get("textId") for e in menu.findall("models/textIdModel")}
            image_ids = {e.get("imageId") for e in menu.findall("models/imageIdModel")}
            with zipfile.ZipFile(output / Path(params.findtext("TextDBFile")).name) as archive:
                for name in archive.namelist():
                    entries = dict(line.split("=", 1) for line in archive.read(name).decode().splitlines())
                    self.assertTrue(text_ids <= entries.keys())
            with zipfile.ZipFile(output / Path(params.findtext("ImageDBFile")).name) as archive:
                self.assertEqual(set(archive.namelist()), {i + ".png" for i in image_ids})
                for name, size in (("55001.png", (63, 54)), ("55002.png", (549, 484))):
                    image = archive.read(name)
                    self.assertEqual(image[:8], b"\x89PNG\r\n\x1a\n")
                    self.assertEqual(struct.unpack(">II", image[16:24]), size)

    def test_shortcut_entries_bear_their_applications_names(self):
        # With none named, the manager's text database is the release's file
        # (make_resources.py, as every release since 0.1 has shipped it), byte
        # for byte: what the car writes has the layout iDrive already reads.
        with tempfile.TemporaryDirectory() as directory:
            subprocess.run(["python3", str(ROOT / "plugin/make_resources.py"), directory], check=True)
            release = (Path(directory) / "NbtManager_ALL_Texts.zip").read_bytes()
        plain, languages = texts()
        self.assertEqual(plain, release)
        self.assertEqual(len(languages), 10)
        self.assertEqual(languages["en-US.txt"],
                         {"100000": "English (US)", "1": "App Manager", "2": "App shortcut 1",
                          "3": "App shortcut 2", "4": "App shortcut 3"})
        self.assertEqual(languages["fr-FR.txt"]["3"], "Raccourci appli 2")
        # Named: the application's name, in every language; the same layout as
        # Python's zipfile writes for that text (deflated, fixed dates).
        data, languages = texts("android-auto", "-", "snes9x_plus")
        for lines in languages.values():
            self.assertEqual((lines["2"], lines["4"]), ("Android Auto", "Snes9x Plus"))
        self.assertEqual(languages["de.txt"]["3"], "App-Kurzbefehl 2")
        same = io.BytesIO()
        with zipfile.ZipFile(io.BytesIO(data)) as archive, zipfile.ZipFile(same, "w") as copy:
            self.assertIsNone(archive.testzip())
            for info in archive.infolist():
                self.assertEqual(info.compress_type, zipfile.ZIP_DEFLATED)
                entry = zipfile.ZipInfo(info.filename, (1980, 1, 1, 0, 0, 0))
                entry.compress_type = zipfile.ZIP_DEFLATED
                entry.external_attr = 0o100644 << 16
                copy.writestr(entry, archive.read(info))
        self.assertEqual(same.getvalue(), data)

    def test_text_database_check_refuses_damage(self):
        """The manager checks a database before it goes in iDrive's folder."""
        with tempfile.TemporaryDirectory() as directory:
            good = Path(directory) / "good.zip"
            subprocess.run([str(TEXTS), str(good), "doom", "-", "-"], check=True)
            data = good.read_bytes()
            check = lambda blob: subprocess.run([str(TEXTS), "--check", str(write(blob))]).returncode
            def write(blob, path=Path(directory) / "test.zip"):
                path.write_bytes(blob)
                return path
            self.assertEqual(check(data), 0)
            self.assertEqual(check(data[:-1]), 1)                      # cut
            self.assertEqual(check(data + b"x"), 1)                    # trailing bytes
            middle = len(data) // 3
            self.assertEqual(check(data[:middle] + bytes([data[middle] ^ 0xFF]) + data[middle + 1:]), 1)
            stored = io.BytesIO()
            with zipfile.ZipFile(stored, "w") as archive:
                with zipfile.ZipFile(io.BytesIO(data)) as source:
                    for info in source.infolist():
                        archive.writestr(info.filename, source.read(info))  # stored
            self.assertEqual(check(stored.getvalue()), 1)
            self.assertEqual(check(b""), 1)

    def test_focus_hold_states_and_events_match_the_plugin(self):
        menu = ET.parse(ROOT / "plugin/NbtManager.xml").getroot().find("pluginApp")
        source = (ROOT / "plugin/plugin.cpp").read_text() + (ROOT / "plugin/focus_events.hpp").read_text()

        def constant(name):
            return re.search(r"const unsigned %s = (\d+);" % name, source).group(1)

        states = {e.get("id"): e for e in menu.findall("hmiStates/hmiState")}
        blank, parent = constant("kBlankState"), constant("kParentState")
        self.assertEqual(states[blank].get("parentId"), parent)
        self.assertIsNone(states[parent].get("parentId"))
        # Nothing on the hold states can be selected or act.
        for state in (blank, parent):
            components = list(states[state].find("components"))
            self.assertTrue(components)
            for component in components:
                self.assertEqual(component.tag, "image")
                self.assertIsNone(component.get("action"))
                self.assertEqual(component.find("properties/property[@id='2']").get("value"), "false")
        events = {e.get("id"): e for e in menu.findall("events/focusEvent")}
        self.assertEqual(events[constant("kHoldEvent")].get("target"), blank)
        # iDrive takes the blank state's event only from its parent, so the
        # entry first opens the parent (top-level, as NBT-AAD's menu).
        self.assertEqual(events[constant("kOpenEvent")].get("target"), parent)
        release = events[constant("kReleaseEvent")].get("targetModel")
        model = menu.find("models/raIntModel[@id='%s']" % release)
        self.assertEqual(model.get("modelType"), "NativeStateID")
        self.assertEqual(model.get("value"), menu.get("insertStateID"))
        # The preview state stays first: plugin states are numbered in XML order.
        self.assertEqual(menu.find("hmiStates/hmiState").get("id"),
                         menu.find("models/raPreviewModel").get("previewState"))
        # 0.18.3 to 0.18.7 opened for the phone with event 54 and popup 53. A
        # phone's opening now asks iDrive for nothing (nbt/gui/phone_show.hpp);
        # event 54 stays declared, unused. The popup, with a focus handler of its
        # own, gets a hold past iDrive's popups (nbt/gui/own_popup.hpp).
        self.assertEqual(events[constant("kPhoneEvent")].get("target"), parent)
        self.assertNotIn(constant("kPhoneEvent"), {constant(n) for n in ("kHoldEvent", "kReleaseEvent", "kOpenEvent")})
        popup_event = menu.find("events/popupEvent[@id='%s']" % constant("kPopupEvent"))
        self.assertIsNotNone(popup_event)
        popup_state = popup_event.get("target")
        source += (ROOT / "plugin/hold_popup_poll.cpp").read_text()
        self.assertEqual(constant("kPopupState"), popup_state)
        runtime = (ROOT / "plugin/phone_runtime.cpp").read_text()
        self.assertNotIn("kPopupEvent", runtime)
        self.assertNotIn("kPhoneEvent", runtime)
        popup = menu.find("hmiStates/popupHmiState[@id='%s']" % popup_state)
        buttons = popup.findall("components/button")
        self.assertEqual(len(buttons), 1)
        action = menu.find("actions/hmiAction[@id='%s']" % buttons[0].get("action"))
        self.assertEqual(action.get("target"), parent)
        # Appended after the hold states: 14 and 15 keep their numbers.
        order = [e.get("id") for e in menu.find("hmiStates")]
        self.assertEqual(order[-1], popup_state)

    def test_shortcut_actions_are_declared_in_the_first_entry(self):
        # NBT-AAD's working favourite entry uses an action its first pluginApp
        # also declares.
        apps = ET.parse(ROOT / "plugin/NbtManager.xml").getroot().findall("pluginApp")
        table = re.search(r"kShortcutActions\[3\] = \{([0-9, ]+)\};",
                          (ROOT / "plugin/shortcut.cpp").read_text()).group(1)
        actions = [int(x) for x in table.split(",")]
        self.assertEqual(len(apps), 4)
        for n, app in enumerate(apps[1:]):
            action = app.find("entryButton").get("action")
            self.assertEqual(int(action), actions[n])
            self.assertIsNotNone(app.find("actions/raAction[@id='%s']" % action))
            self.assertIsNotNone(apps[0].find("actions/raAction[@id='%s']" % action))
            self.assertIsNotNone(app.find("entryButton/properties/property[@id='55']"))
        # The plugin hides the entries with nothing assigned by their entryButton ids.
        buttons = re.search(r"kEntryButtons\[3\] = \{([0-9, ]+)\};",
                            (ROOT / "plugin/shortcut.cpp").read_text()).group(1)
        self.assertEqual([int(x) for x in buttons.split(",")],
                         [int(app.find("entryButton").get("id")) for app in apps[1:]])

    def test_ids_are_unique_across_the_file(self):
        # BMW's plugins (SecurityMenu: ten pluginApps) never reuse an id for two
        # things. Up to 0.16 raActions 3 and 4 had the ids of the App Manager's
        # text and image models, and iDrive delivered no App shortcut press. An
        # action declared again (in the first pluginApp too) stays an action.
        seen = {}
        for element in ET.parse(ROOT / "plugin/NbtManager.xml").getroot().iter():
            ident = element.get("id")
            if ident is None or element.tag == "property":  # a property's id is its kind
                continue
            if element.tag == "raAction" and seen.get(ident) == "raAction":
                continue
            self.assertNotIn(ident, seen, "id %s: %s and %s" % (ident, seen.get(ident), element.tag))
            seen[ident] = element.tag

    def test_original_nbt_files(self):
        # docs/original-nbt.md: no Custom entries there, and its loader opens <file> as written.
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory)
            subprocess.run(["python3", str(ROOT / "plugin/make_resources.py"), "--original-nbt",
                            directory], check=True)
            evo = (ROOT / "plugin/NbtManager.xml").read_text()
            nbt = (output / "NbtManager.xml").read_text()
            apps = ET.fromstring(nbt).findall("pluginApp")
            self.assertEqual(len(apps), 4)
            for app in apps:
                self.assertEqual(app.get("applicationType"), "Multimedia")
                for name in ("entryButtonFocusID", "insertAfterFocusID", "insertStateID"):
                    self.assertIsNone(app.get(name))
            # Event 51 returns to the original NBT's Multimedia list (native state 617, from
            # its HMI generation rules; docs/controller-input.md), Evo's to 20.
            menu = apps[0]
            source = (ROOT / "plugin/focus_events.hpp").read_text()
            event = re.search(r"const unsigned kReleaseEvent = (\d+);", source).group(1)
            release = {e.get("id"): e for e in menu.findall("events/focusEvent")}[
                event].get("targetModel")
            model = menu.find("models/raIntModel[@id='%s']" % release)
            self.assertEqual(model.get("modelType"), "NativeStateID")
            self.assertEqual(model.get("value"), "617")
            # The hold's states come first: from the list, this iDrive opens a pluginApp's
            # first declared state and its children only (docs/original-nbt.md). Evo keeps
            # the preview state first.
            def states(root):
                return [(state.tag, state.get("id"), state.get("parentId"))
                        for state in root.find("pluginApp/hmiStates")]
            self.assertEqual(states(ET.fromstring(nbt)),
                             [("hmiState", "15", None), ("hmiState", "14", "15"),
                              ("hmiState", "10", None), ("popupHmiState", "18", None)])
            self.assertEqual([ident for _, ident, _ in states(ET.fromstring(evo))],
                             ["10", "15", "14", "18"])
            hold = {e.get("id"): e.get("target") for e in menu.findall("events/focusEvent")}
            self.assertEqual((hold["52"], hold["50"]), ("15", "14"))
            # Each focusEvent takes ten uses there: declared once per turn the plugin takes.
            turns, step = (int(re.search(r"const unsigned %s = (\d+);" % name, source).group(1))
                           for name in ("kFocusTurns", "kFocusTurnStep"))
            events = {int(e.get("id")): (e.get("target"), e.get("targetModel"))
                      for e in menu.findall("events/focusEvent")}
            self.assertEqual(sorted(events), sorted([54] + [first + turn * step for first in (50, 51, 52)
                                                            for turn in range(turns)]))
            for turn in range(turns):
                for first in (50, 51, 52):
                    self.assertEqual(events[first + turn * step], events[first])
            ids = [e.get("id") for e in ET.fromstring(nbt).iter()
                   if e.get("id") and e.tag not in ("property", "raAction")]
            self.assertEqual(len(ids), len(set(ids)))
            actions = {e.get("id") for e in ET.fromstring(nbt).iter("raAction")}
            self.assertFalse(actions & set(ids))

            # Only the pluginApp start tags, that value, that order and the turns differ.
            def strip(text):
                text = re.sub(r' *<focusEvent id="(\d+)" [^>]*/>\n',
                              lambda e: "" if int(e.group(1)) > step else e.group(0), text)
                text = re.sub(r'modelType="NativeStateID" value="\d+"', "NativeStateID", text)
                return re.sub(r"<pluginApp [^>]*>", "<pluginApp>", text)
            preview = re.search(r'^ *<hmiState id="10" .*?</hmiState>\n', evo, re.S | re.M).group(0)
            self.assertEqual(nbt.count(preview), 1)
            self.assertEqual(strip(nbt).replace(preview, ""), strip(evo).replace(preview, ""))
            self.assertLess(nbt.index('<hmiState id="14"'), nbt.index(preview))
            self.assertLess(nbt.index(preview), nbt.index("<popupHmiState"))
            self.assertEqual(evo.count('modelType="NativeStateID" value="20"'), 1)
            manifest = ET.parse(output / "NbtManager.manifest").getroot()
            self.assertEqual(manifest.findtext("file"), "{pluginDir}/libNbtManager.so")
            self.assertEqual(manifest.findtext("type"), "App")
            self.assertEqual(manifest.findtext("name"), "NbtManager")


if __name__ == "__main__":
    unittest.main()
