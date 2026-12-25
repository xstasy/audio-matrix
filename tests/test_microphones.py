import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "routing"))
import microphones as mic
import switch_outputs


class MicrophoneTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.config = Path(tmp.name) / "matrix.conf"
        self.original = '{"node.name": "voice_in", "target.object": "alsa_input.old"}'
        self.config.write_text(self.original)
        self.enterContext(patch.object(mic, "CONFIG", self.config))
        self.enterContext(patch.object(switch_outputs, "CONFIG", self.config))
        self.enterContext(patch.object(mic.time, "sleep"))
        self.run_cmd = self.enterContext(patch.object(mic.subprocess, "run"))
        self.restart = self.enterContext(patch.object(mic, "restart_matrix"))
        self.capture = self.enterContext(patch.object(mic, "capture"))

    def test_delayed_move(self):
        self.capture.side_effect = [{"index": 6, "source": 1}, StopIteration,
                                    {"source": 4294967295}, {"source": 2}]
        mic.switch("alsa_input.new", 2)
        self.assertIn("alsa_input.new", self.config.read_text())
        self.run_cmd.assert_called_once()
        self.restart.assert_not_called()

    def test_failure_restores_source(self):
        self.capture.return_value = {"index": 6, "source": 1}
        with self.assertRaises(RuntimeError):
            mic.switch("alsa_input.new", 2)
        self.assertEqual(self.config.read_text(), self.original)
        self.assertEqual(self.run_cmd.call_args.args[0][-1], "1")

    def test_reload_rollback(self):
        self.capture.return_value = {"source": 1}
        with self.assertRaises(RuntimeError):
            mic.switch("alsa_input.new", 2, True)
        self.assertEqual(self.config.read_text(), self.original)
        self.assertEqual(self.restart.call_count, 2)

    def test_recovery_skips_locked_switch(self):
        with patch.dict(mic.os.environ, XDG_RUNTIME_DIR=str(self.config.parent)), mic.lock_file() as lock:
            mic.fcntl.flock(lock, mic.fcntl.LOCK_EX)
            self.assertFalse(mic.recover())
            self.capture.assert_not_called()
