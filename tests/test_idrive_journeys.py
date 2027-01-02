# SPDX-License-Identifier: MPL-2.0
"""Drives with an application on the screen: the plugin and the capture shim as built for the car,
whole, in a scripted iDrive (tests/idrive_scene.hpp). Each says what the panel showed, in order."""
import os
import subprocess
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BUILD = Path(os.environ.get("NBT_BUILD_DIR", ROOT / "build"))
UNITS = ("qnx6.5-armv7le", "qnx6.5-x86", "linux3.12-armv7hf")
# What iDrive gets of MENU and BACK while an application is shown, the plugin reads from the capture shim.
SHIM = UNITS[:1]


class IdriveJourneys(unittest.TestCase):
    def drive(self, name, units=UNITS):
        for unit in units:
            with self.subTest(unit):
                ran = subprocess.run([BUILD / "idrive-journeys", name, unit], capture_output=True, text=True,
                                     timeout=60)
                self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)

    def test_the_menu_opens_and_closes(self):
        self.drive("menu")

    def test_the_menu_opens_the_thirtieth_time(self):
        self.drive("menu-30")

    def test_the_phone_opens_the_menu(self):
        self.drive("phone")

    def test_android_auto_back_after_a_call_handled_with_the_knob(self):
        self.drive("call-knob")

    def test_android_auto_back_when_idrive_goes_to_its_own_screen_after_the_call(self):
        self.drive("call-idrive")

    def test_menu_pressed_during_a_call_keeps_idrive(self):
        self.drive("call-menu", SHIM)

    def test_android_auto_back_after_a_reverse_of_half_a_second(self):
        self.drive("reverse-short")

    def test_the_menu_opened_as_reverse_ends_stays(self):
        self.drive("reverse-menu")

    def test_another_application_opened_as_reverse_ends_stays(self):
        self.drive("reverse-other")

    def test_a_game_back_after_reverse_and_not_from_an_old_note(self):
        self.drive("reverse-game")

    def test_idrive_stands_still_over_an_application(self):
        self.drive("idrive-hangs")

    def test_the_menu_opens_under_a_popup_of_idrives(self):
        self.drive("entry-popup")

    def test_back_held_leaves_for_the_menu_without_idrive_between(self):
        for name in ("back-down", "back-up"):
            with self.subTest(name):
                self.drive(name, SHIM)


if __name__ == "__main__":
    unittest.main()
