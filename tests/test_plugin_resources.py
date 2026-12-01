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
            subprocess.run([str(TEXTS), str(output / "NbtManager_ALL_Texts.zip")], check=True)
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
        # The release's copy: no application assigned, the same bytes every time.
        plain, languages = texts()
        self.assertEqual(plain, texts()[0])
        self.assertEqual(len(languages), 10)
        self.assertEqual(languages["en-US.txt"],
                         {"100000": "English (US)", "1": "App Manager", "2": "App shortcut 1",
                          "3": "App shortcut 2", "4": "App shortcut 3"})
        self.assertEqual(languages["fr-FR.txt"]["3"], "Raccourci appli 2")
        # Assigned: the application's name, in every language; stored entries.
        data, languages = texts("android-auto", "-", "snes9x_plus")
        for lines in languages.values():
            self.assertEqual((lines["2"], lines["4"]), ("Android Auto", "Snes9x Plus"))
        self.assertEqual(languages["de.txt"]["3"], "App-Kurzbefehl 2")
        with zipfile.ZipFile(io.BytesIO(data)) as archive:
            self.assertIsNone(archive.testzip())
            self.assertEqual({i.compress_type for i in archive.infolist()}, {zipfile.ZIP_STORED})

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


if __name__ == "__main__":
    unittest.main()
