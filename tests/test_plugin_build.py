# SPDX-License-Identifier: MPL-2.0
"""Rebuilding unchanged plugin code must not force another iDrive restart."""
from pathlib import Path
import os
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class PluginBuildTests(unittest.TestCase):
    def test_entry_guard_object_does_not_depend_on_build_time(self):
        with tempfile.TemporaryDirectory() as temporary:
            objects = []
            for index, (date, time) in enumerate((('Jan  1 2026', '01:02:03'),
                                                 ('Dec 31 2027', '23:59:58'))):
                output = Path(temporary) / f'guard-{index}.o'
                subprocess.run([os.environ.get('CXX', 'g++'), '-std=c++11', '-O2',
                    '-fno-exceptions', '-fno-rtti', '-Wno-builtin-macro-redefined',
                    f'-D__DATE__="{date}"', f'-D__TIME__="{time}"', '-Iinclude',
                    '-c', 'plugin/entry_guard.cpp', '-o', str(output)], cwd=ROOT, check=True,
                    capture_output=True)
                objects.append(output.read_bytes())
            self.assertEqual(objects[0], objects[1],
                             'build time changed the plugin and would request an iDrive restart')
