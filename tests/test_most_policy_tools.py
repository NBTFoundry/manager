# SPDX-License-Identifier: MPL-2.0
"""Signing-tool policy validation must agree with the native policy contract."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import bridge


class MostPolicyToolTests(unittest.TestCase):
    def test_subscriptions_need_concrete_covered_functions(self):
        valid = "sub:05.00.621,rx:*.*.*"
        self.assertEqual(bridge.most_policy(valid), valid)
        for bad in ("sub:05.00.621", "rx:05.01.*,sub:05.00.621", "rx:*.*.*,sub:05.*.621",
                    "rx:*.*.*,sub:05.00.*", "rx:*.*.*,sub:05.00.001", "rx:*.*.*,sub:01.00.100",
                    "rx:*.*.*,sub:05.00.621,sub:05.00.621", "tx:*.00.*", "tx:*.*.621"):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                bridge.most_policy(bad)
        self.assertEqual(bridge.most_policy("tx:82.00.*"), "tx:82.00.*")
        # Bridge 1.9: any command, and a reserved function a rule names.
        for sends in ("tx:*.*.*", "tx:05.*.002", "tx:05.00.000"):
            with self.subTest(sends=sends):
                bridge.requirement("1.9", "most", "", sends)
                with self.assertRaisesRegex(ValueError, "bridge 1.9"):
                    bridge.requirement("1.8", "most", "", sends)

    def test_subscription_limit_and_minor(self):
        policy = "rx:*.*.*" + "".join(",sub:05.00.%03X" % (3 + i) for i in range(32))
        bridge.most_policy(policy)
        bridge.requirement("1.2", "most", "", policy)
        with self.assertRaises(ValueError):
            bridge.most_policy(policy + ",sub:05.00.FFF")
        with self.assertRaisesRegex(ValueError, "bridge 1.2"):
            bridge.requirement("1.1", "most", "", policy)


class DiagPolicyToolTests(unittest.TestCase):
    def test_twelve_rules_from_bridge_1_20(self):
        nine = ",".join("%02x:read" % ecu for ecu in (0x01, 0x10, 0x12, 0x13, 0x18, 0x19, 0x29, 0x40, 0x63))
        self.assertEqual(bridge.diag_policy(nine), nine)
        bridge.requirement("1.20", "", "diag", diag=nine)
        with self.assertRaisesRegex(ValueError, "bridge 1.20"):
            bridge.requirement("1.19", "", "diag", diag=nine)
        bridge.requirement("1.8", "", "diag", diag=nine[:nine.rindex(",")])
        twelve = ",".join("%02x:read" % ecu for ecu in range(0x60, 0x6c))
        bridge.diag_policy(twelve)
        with self.assertRaises(ValueError):
            bridge.diag_policy(twelve + ",6c:read")

    def test_mhd_monitor_from_bridge_1_24(self):
        for policy in ("12:mhd-monitor", "12:read+codes+mhd-monitor+clear+drive,13:read"):
            self.assertEqual(bridge.diag_policy(policy), policy)
            bridge.requirement("1.24", "", "diag", diag=policy)
            with self.assertRaisesRegex(ValueError, "mhd-monitor requires bridge 1.24"):
                bridge.requirement("1.23", "", "diag", diag=policy)
        for bad in ("12:mhd-monitor+read", "12:clear+mhd-monitor", "12:mhd-monitor+drive", "12:mhd"):
            with self.subTest(policy=bad), self.assertRaises(ValueError):
                bridge.diag_policy(bad)

    def test_mhd_control_from_bridge_1_27(self):
        for policy in ("12:mhd-control", "12:read+control+mhd-control+drive,13:read"):
            self.assertEqual(bridge.diag_policy(policy), policy)
            bridge.requirement("1.27", "", "diag", diag=policy)
            with self.assertRaisesRegex(ValueError, "mhd-control requires bridge 1.27"):
                bridge.requirement("1.26", "", "diag", diag=policy)
        for bad in ("12:mhd-control+read", "12:mhd-control+control", "12:mhd-control+drive"):
            with self.subTest(policy=bad), self.assertRaises(ValueError):
                bridge.diag_policy(bad)


if __name__ == "__main__":
    unittest.main()
