# SPDX-License-Identifier: MPL-2.0
"""Check the QNX worker's compile and link commands without a QNX installation."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class HudBuildTests(unittest.TestCase):
    def worker(self, cpu, *options):
        # Skip the external SDK archives and the SDP's USB library. Keep the
        # actual Manager archive, display compilation and worker link recipes.
        env = os.environ.copy()
        for key in ('MAKEFLAGS', 'MFLAGS', 'MAKEOVERRIDES', 'KOMBI_OUTPUT', 'OBJ_DIR'):
            env.pop(key, None)
        with tempfile.TemporaryDirectory() as work:
            result = subprocess.run([
                'nice', 'make', '-j', str(os.cpu_count() or 1), '--no-print-directory', '-n', 'qnx',
                'BUILD_DIR=' + work, 'QNX_CPU=' + cpu, 'QNX_SCREEN_LIBDIR=/screen',
                'QNX_TARGET=' + work, '-o', f'{work}/{cpu}/lib/libusbdi.a',
                'QNX_LIBS=$(QNX_LIB)', 'GUI_LVGL_QNX_LIBS=', *options,
            ], cwd=ROOT, env=env, check=True, capture_output=True, text=True)
        lines = result.stdout.splitlines()
        display, = (line for line in lines if ' -c src/process/display.cpp ' in line)
        worker, = (line for line in lines if line.endswith('/nbt-managerd-qnx'))
        self.assertIn(' -c src/process/display_most.cpp ', result.stdout)
        self.assertIn(' -c src/process/display_ip.cpp ', result.stdout)
        return display, worker

    def test_evo_includes_pip_by_default(self):
        display, worker = self.worker('armle-v7')
        self.assertIn('-DNBT_KOMBI_PIP', display.split())
        self.assertIn('/kombi/factory/session.o', worker)
        self.assertIn('-lscreen', worker.split())

    def test_original_nbt_and_explicit_opt_out_omit_pip(self):
        for cpu, options in [('x86', []), ('armle-v7', ['KOMBI_OUTPUT=off'])]:
            with self.subTest(cpu=cpu):
                display, worker = self.worker(cpu, *options)
                self.assertNotIn('-DNBT_KOMBI_PIP', display.split())
                self.assertNotIn('/kombi/factory/', worker)
                self.assertNotIn('-lscreen', worker.split())
