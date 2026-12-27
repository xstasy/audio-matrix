"""Verify the Matrix shader dispatch order and all built-in parameter sets."""

import json
import unittest
from pathlib import Path


class CatalogTest(unittest.TestCase):
    def test_matrix(self):
        folder = Path(__file__).resolve().parents[1] / "src/panel/visuals"
        modes = json.loads((folder / "matrix.json").read_text())
        shader = (folder / "matrix.glsl").read_text()
        expected = [
            ("Spectra Bars", 4),
            ("Digital Rain", 4),
            ("Scrolling Text", 6),
            ("Aurora Grid", 4),
            ("Spin Daddy", 4),
            ("Watson and Crick", 6),
            ("Light Rays", 4),
            ("Club Strobe", 4),
            ("Waterfall", 4),
            ("Cell Block 4", 4),
            ("Pitch Stream", 4),
            ("Disco Drift", 4),
            ("GIF Matrix", 4),
            ("Test Pattern", 4),
        ]
        self.assertEqual([(m["name"], len(m["presets"])) for m in modes], expected)
        self.assertEqual([m["name"] for m in modes if m.get("text")], ["Scrolling Text"])
        clock = next(p for p in modes[2]["presets"] if p[0] == "Clock Wall")
        self.assertEqual(clock[2][0], 0)
        self.assertEqual(clock[3], "{TIME}")
        for index, mode in enumerate(modes):
            with self.subTest(mode=mode["name"]):
                if index + 1 < len(modes):
                    self.assertRegex(shader, rf"\bid\s*==\s*{index}\b")
                controls = mode["controls"]
                self.assertEqual(len(controls), 8)
                self.assertEqual([c[0] for c in controls[4:]], ["LED pitch", "Dot gap", "Glow", "LED profile"])
                self.assertEqual(controls[7][4], ["RGB panel", "Red badge"])
                self.assertEqual(len({row[0] for row in controls}), len(controls))
                presets = mode["presets"] + [["Default", mode["color"], [c[3] for c in controls]]]
                self.assertEqual(len({p[0].casefold() for p in presets}), len(presets))
                for label, color, values, *text in presets:
                    if text:
                        self.assertTrue(mode.get("text"))
                        self.assertEqual(len(text), 1)
                        self.assertTrue(text[0].strip())
                    self.assertTrue(label.strip())
                    self.assertRegex(color, r"^#[a-fA-F0-9]{6}$")
                    self.assertEqual(len(values), len(controls))
                    for value, (key, low, high, _, *options) in zip(values, controls):
                        self.assertTrue(low <= value <= high and low < high, (label, key, value))
                        if options:
                            self.assertEqual(len(options), 1)
                            self.assertEqual(low, 0)
                            self.assertEqual(len(set(options[0])), high + 1)
                            self.assertTrue(float(value).is_integer(), (label, key, value))


if __name__ == "__main__":
    unittest.main()
