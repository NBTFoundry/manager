# SPDX-License-Identifier: MPL-2.0
"""Every ending a crash report can name is read whole from the sources (tools/check_crash_rules.py):
one read short passes no rule of the phone app, or the wrong one."""
import re
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

import check_crash_rules


class CrashRules(unittest.TestCase):
    def test_every_ending_is_read_whole(self):
        endings = check_crash_rules.endings()
        for text in endings:
            self.assertEqual(text, text.strip(), "cut short: a text named by a macro nobody found")
            self.assertNotIn("NBT_", text)
        # The limit in the text is the one the launcher and the host wait.
        limits = (ROOT / "include/nbt/time_limits.h").read_text()
        seconds = int(re.search(r"NBT_PROCESS_READY_MS (\d+)u", limits).group(1)) // 1000
        self.assertIn(f"manager GUI not ready within {seconds} s", endings)
        self.assertIn(f"stopped: it did not signal ready (write 'R' to fd 3) within {seconds} s", endings)


if __name__ == "__main__":
    unittest.main()
