"""Validate all clock presets, display controls and Qt shader targets."""

import json
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1] / "src/panel/visuals"
CLOCKS = [
    ("Water Beads", 6), ("Chronodust", 3), ("Fluidic Time", 6),
    ("Time Displacement", 3), ("Daft Time", 5), ("Flip Clock", 5),
    ("Time After Time", 6), ("Time Slip", 3), ("Time Balls", 3),
    ("Broadcast", 9), ("Clock Braun", 8),
]


class Clocks(unittest.TestCase):
    def test_catalog(self):
        modes = json.loads((ROOT / "time.json").read_text())
        self.assertEqual([(m["name"], len(m["presets"])) for m in modes], CLOCKS)
        for mode in modes:
            with self.subTest(clock=mode["name"]):
                controls = mode["controls"]
                self.assertEqual(len(controls), 8)
                self.assertEqual(len({c[0] for c in controls}), len(controls))
                if mode["name"] != "Clock Braun":
                    self.assertEqual(controls[0][:3], ["Seconds", 0, 1])
                    self.assertEqual(controls[-1], ["Display", 0, 3, 0])
                presets = [["Default", mode["color"], [c[3] for c in controls]], *mode["presets"]]
                self.assertEqual(len({p[0].lower() for p in presets}), len(presets))
                self.assertEqual(len({tuple(p[2]) for p in presets}), len(presets))
                for label, color, values in presets:
                    self.assertTrue(label.strip())
                    self.assertNotRegex(label.lower(), "arcade|game")
                    self.assertRegex(color, r"^#[A-Fa-f0-9]{6}$")
                    self.assertEqual(len(controls), len(values))
                    for (field, low, high, _), value in zip(controls, values):
                        self.assertTrue(low < high and low <= value <= high, (label, field))

    def test_bake(self):
        shader = "\n".join((ROOT / f"{name}.glsl").read_text() for name in ("header", "time", "footer"))
        dispatch = [int(i) for i in re.findall(r"\bid\s*==\s*(\d+)\b", shader)]
        self.assertEqual(dispatch, list(range(len(CLOCKS) - 1)))
        baker = shutil.which("qsb") or "/usr/lib/qt6/bin/qsb"
        if not Path(baker).is_file():
            self.skipTest("Qt shader baker unavailable")
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp) / "time.frag"
            output = source.with_suffix(".qsb")
            source.write_text(shader)
            subprocess.run([baker, "--glsl", "330,300 es", "-o", output, source], check=True)
            self.assertGreater(output.stat().st_size, 0)


if __name__ == "__main__":
    unittest.main()
