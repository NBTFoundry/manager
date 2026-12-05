# SPDX-License-Identifier: MPL-2.0
"""QNX adapter selection on fake libusbdi; not physical Apple compatibility."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

BUILD = Path(os.environ.get('NBT_BUILD_DIR', Path(__file__).resolve().parents[1] / 'build'))
# mode: (opens, the configurations selected)
MODES = {'mux': ('open', []), 'other': ('refuse', []), 'busy': ('refuse', []),
         'config3': ('open', ['CONFIG 3']), 'unconfigured': ('open', ['CONFIG 1'])}


class AppleUsbTests(unittest.TestCase):
    def run_probe(self, client, mode):
        with tempfile.TemporaryDirectory() as temporary:
            log = Path(temporary) / 'usb.log'
            result = subprocess.run([BUILD / 'apple-port-probe', client, MODES[mode][0]],
                env=dict(os.environ, NBT_TEST_USBDI_LIBRARY=str(BUILD / 'libfake_usbdi.so'),
                    NBT_FAKE_APPLE_MODE=mode, NBT_FAKE_USBDI_LOG=str(log)),
                capture_output=True, timeout=5)
            self.assertEqual(result.returncode, 0, result.stderr)
            return log.read_text().splitlines() if log.exists() else []

    def test_an_allowed_phone_link_selects_only_the_mux_configuration(self):
        for mode, (_, selected) in MODES.items():
            with self.subTest(mode=mode):
                lines = self.run_probe('phones', mode)
                # Selected once, although the link is opened five times.
                self.assertEqual([line for line in lines if line.startswith('CONFIG')], selected)
                for never in ('APPLE CONTROL', 'INTERFACE', 'RESET'):
                    self.assertNotIn(never, lines)

    def test_iphones_are_left_alone_without_the_allowance(self):
        for mode in MODES:
            for client in ('accessory', 'denied'):
                with self.subTest(mode=mode, client=client):
                    lines = self.run_probe(client, mode)
                    for never in ('APPLE CONTROL', 'INTERFACE', 'RESET'):
                        self.assertNotIn(never, lines)
                    self.assertFalse([line for line in lines if line.startswith('CONFIG')])


if __name__ == '__main__':
    unittest.main()
