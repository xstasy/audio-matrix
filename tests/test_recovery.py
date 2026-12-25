import os
import sys
import unittest
from pathlib import Path
from unittest.mock import call, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "routing"))
import recovery as r


class RecoveryTests(unittest.TestCase):
    def test_events(self):
        uid = str(os.getuid())
        entry = {"_UID": uid, "SYSLOG_IDENTIFIER": "discord",
                 "MESSAGE": "blackbox: ❌ render-process-gone { reason: 'crashed', exitCode: 133 }"}
        self.assertEqual(r.event(entry), "crash")
        self.assertIsNone(r.event(dict(entry, _UID="another")))
        self.assertIsNone(r.event(dict(entry, MESSAGE="11 render-process-gone listeners added")))
        self.assertEqual(r.event({"COREDUMP_COMM": "Discord", "COREDUMP_UID": uid}), "crash")
        self.assertEqual(r.event({"_UID": uid, "_SYSTEMD_USER_UNIT": r.PORTALS[0],
                                  "MESSAGE": "PipeWire remote error: -2 no global"}), "portal")

    def repairs(self, *checks, full=True, manual=False, portal=False):
        with patch.object(r, "check", side_effect=checks), patch.object(r, "restart") as restart, \
             patch.object(r, "publish"), patch.object(r.time, "sleep"), \
             patch.object(r, "enabled", return_value=full):
            r.recover(manual, portal)
            return restart.call_args_list

    def test_healthy_and_disconnected(self):
        self.assertEqual(self.repairs(set(), set()), [])
        self.assertEqual(self.repairs({"A0 offline"}, {"A0 offline"}), [])

    def test_soft_recovery(self):
        self.assertEqual(self.repairs(set(), set(), portal=True), [call(*r.PORTALS)])
        self.assertEqual(self.repairs(set(), set(), manual=True), [call(*r.PORTALS)])
        self.assertEqual(self.repairs({"Voice Mic"}, set()), [call(*r.MATRIX)])

    def test_escalation(self):
        broken = {"A2"}
        self.assertEqual(self.repairs(broken, broken, full=False), [])
        self.assertEqual(self.repairs(broken, broken, set()),
                         [call(*r.STACK, *r.MATRIX), call(*r.PORTALS)])


if __name__ == "__main__":
    unittest.main()
