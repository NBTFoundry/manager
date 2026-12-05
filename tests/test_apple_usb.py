# SPDX-License-Identifier: MPL-2.0
"""QNX adapter selection on fake libusbdi; not physical Apple compatibility."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

BUILD = Path(os.environ.get('NBT_BUILD_DIR', Path(__file__).resolve().parents[1] / 'build'))

class AppleUsbTests(unittest.TestCase):
    def test_phone_mode_selects_only_current_mux_and_never_asks_aoa(self):
        for mode in ('mux', 'other', 'unconfigured', 'busy'):
            for client in ('phones', 'accessory'):
                with self.subTest(mode=mode, client=client), tempfile.TemporaryDirectory() as temporary:
                    log = Path(temporary) / 'usb.log'
                    result = subprocess.run([BUILD / 'apple-port-probe', client, mode],
                        env=dict(os.environ, NBT_TEST_USBDI_LIBRARY=str(BUILD / 'libfake_usbdi.so'),
                            NBT_FAKE_APPLE_MODE=mode, NBT_FAKE_USBDI_LOG=str(log)),
                        capture_output=True, timeout=5)
                    self.assertEqual(result.returncode, 0, result.stderr)
                    lines = log.read_text().splitlines() if log.exists() else []
                    self.assertNotIn('APPLE CONTROL', lines)
                    self.assertNotIn('CONFIG', lines)
                    self.assertNotIn('INTERFACE', lines)
                    self.assertNotIn('RESET', lines)

if __name__ == '__main__':
    unittest.main()
