"""Validate the analyzer catalog and its interface to the Qt canvas."""

import json
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1] / "src/panel/visuals"
SCENES = [
    ("Spectrum Analyzer", 18), ("Oscilloscope Glow", 18), ("Oscilloscope", 18),
    ("Peak Meter", 3), ("VU Meter", 13), ("Timeline", 15), ("Spectrum", 3),
]


class Analytics(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.catalog = json.loads((ROOT / "analytics.json").read_text())
        cls.modes = {m["name"]: m for m in cls.catalog}
        cls.shader = (ROOT / "analytics.glsl").read_text()

    def test_catalog(self):
        self.assertEqual([(m["name"], len(m["presets"])) for m in self.catalog], SCENES)
        for mode in self.catalog:
            with self.subTest(scene=mode["name"]):
                controls = mode["controls"]
                self.assertTrue(1 <= len(controls) <= 16)
                self.assertEqual(len({c[0] for c in controls}), len(controls))
                presets = [["Default", mode["color"], [c[3] for c in controls]], *mode["presets"]]
                self.assertEqual(len({p[0].lower() for p in presets}), len(presets))
                self.assertEqual(len({tuple(p[2]) for p in presets}), len(presets))
                for label, color, values in presets:
                    self.assertTrue(label.strip())
                    self.assertRegex(color, r"^#[A-Fa-f0-9]{6}$")
                    self.assertEqual(len(values), len(controls))
                    for (field, low, high, _, *options), value in zip(controls, values):
                        self.assertTrue(low < high and low <= value <= high, (label, field))
                        if options:
                            self.assertEqual(len(options), 1)
                            self.assertEqual(low, 0)
                            self.assertEqual(len(options[0]), high + 1)
                            self.assertEqual(len(set(options[0])), high + 1)
                            self.assertTrue(options[0][value])

    def test_history_and_peak_contract(self):
        for name in ("Peak Meter", "VU Meter"):
            controls = self.modes[name]["controls"]
            self.assertEqual(controls[4], ["Hold time (ms)", 200, 5000, 1500])
            self.assertEqual(controls[5], ["Decay (dB/s)", 6, 96, 24])
        self.assertEqual(self.shader.count("ub.peaks[side+2]"), 2)
        timeline = self.modes["Timeline"]
        self.assertEqual(timeline["controls"][0], ["Scroll speed (s)", 1, 60, 5])
        self.assertEqual({p[2][1] for p in timeline["presets"]}, {0, 1})
        self.assertIn("texture(letters,vec2(x,.5)).rgb", self.shader)
        self.assertIn("sampleData.r:sampleData.g", self.shader)
        self.assertIn("(s.rg*2.-1.)*s.a", self.shader)

    def test_distinct_presets(self):
        def style(name, preset, index):
            mode = self.modes[name]
            values = next(p[2] for p in mode["presets"] if p[0] == preset)
            return mode["controls"][index][4][values[index]]

        self.assertEqual(style("Oscilloscope", "Dual Trace", 1), "Stereo split")
        self.assertEqual(style("Oscilloscope", "Ghost X-Y", 0), "Stereo X-Y")
        self.assertEqual(style("Oscilloscope Glow", "Depth Echo", 5), "Wire echo")
        self.assertEqual(style("Spectrum Analyzer", "Stereo Ember", 4), "Stereo center out")
        self.assertEqual(style("Spectrum Analyzer", "Echo 3D", 2), "Echo 3D")
        self.assertEqual(style("Spectrum", "Stereo", 0), "Stereo split")
        self.assertEqual(style("Timeline", "EQ Deck", 3), "EQ color")
        for preset in self.modes["VU Meter"]["controls"][0][4]:
            self.assertEqual(style("VU Meter", preset, 0), preset)

    def test_bake(self):
        self.assertEqual({int(i) for i in re.findall(r"param\((\d+)\)", self.shader)}, set(range(16)))
        baker = shutil.which("qsb") or "/usr/lib/qt6/bin/qsb"
        if not Path(baker).is_file():
            self.skipTest("Qt shader baker unavailable")
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp) / "analytics.frag"
            output = source.with_suffix(".qsb")
            source.write_text("\n".join((ROOT / f"{name}.glsl").read_text()
                                        for name in ("header", "analytics", "footer")))
            subprocess.run([baker, "--glsl", "330,300 es", "-o", output, source], check=True)
            self.assertGreater(output.stat().st_size, 0)


if __name__ == "__main__":
    unittest.main()
