# SPDX-License-Identifier: MPL-2.0
"""The real USB adapter must not block Manager or churn a failing device."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

BUILD = Path(os.environ.get('NBT_BUILD_DIR', Path(__file__).resolve().parents[1] / 'build'))

class PhoneUsbLifecycleTests(unittest.TestCase):
    def run_probe(self, mode, **settings):
        with tempfile.TemporaryDirectory() as temporary:
            log = Path(temporary) / 'usb.log'
            result = subprocess.run([BUILD / 'phone-usb-lifecycle-probe', mode], capture_output=True,
                timeout=12, env=dict(os.environ, NBT_TEST_USBDI_LIBRARY=str(BUILD / 'libfake_usbdi.so'),
                    NBT_FAKE_USBDI_LOG=str(log), NBT_FAKE_USBDI_TRACE_CONNECT='1', **settings))
            self.assertEqual(result.returncode, 0, result.stderr + result.stdout)
            return log.read_text().splitlines() if log.exists() else []

    def test_slow_usb_does_not_block_start_stop_or_destruction(self):
        lines = self.run_probe('slow', NBT_FAKE_USBDI_CONNECT_DELAY_MS='600')
        self.assertNotIn('START', lines)

    def test_application_host_waits_outside_manager_for_usb_handoff(self):
        self.run_probe('handoff', NBT_FAKE_USBDI_CONNECT_DELAY_MS='600')

    def test_unavailable_usb_does_not_block_manager(self):
        self.run_probe('missing', NBT_FAKE_USBDI_CONNECT_FAIL='1')

    def test_positive_descriptor_configuration_result_is_success(self):
        self.run_probe('stream', NBT_TEST_FCNTL_POSITIVE='1')

    def test_phone_attached_before_manager_starts_is_available(self):
        lines = self.run_probe('stream', NBT_FAKE_USBDI_PREATTACHED='1')
        self.assertNotIn('RESET', lines)

    def test_preconnected_phone_waits_for_accessory_owner(self):
        self.run_probe('occupied', NBT_FAKE_USBDI_PREATTACHED='1')

    def test_phone_returns_to_manager_after_accessory_app_releases_usb(self):
        lines = self.run_probe('returning', NBT_FAKE_USBDI_PREATTACHED='1',
                               NBT_FAKE_RESET_TO_PHONE='1')
        self.assertEqual(lines.count('RESET'), 1)
        self.assertLess(lines.index('RESET'), lines.index('STRING 0 NBTFoundry'))
        self.assertLess(lines.index('STRING 1 Manager'), lines.index('START'))

    def test_failed_reads_back_off_instead_of_reopening_continuously(self):
        lines = self.run_probe('retry', NBT_FAKE_USBDI_READ_FAIL='1')
        failures = lines.count('READ FAIL')
        self.assertGreater(failures, 0)
        self.assertLessEqual(failures, 24)  # eight receive slots, <=3 attempts in 5.8 s

if __name__ == '__main__':
    unittest.main()
