"""Verify the Winamp Tribute shader dispatch order and all built-in parameter sets."""

import json
import re
import unittest
from pathlib import Path


class CatalogTest(unittest.TestCase):
    def test_winamp(self):
        folder = Path(__file__).resolve().parents[1] / "src/panel/visuals"
        modes = json.loads((folder / "winamp.json").read_text())
        shader = (folder / "winamp.glsl").read_text()
        expected = [
            ("Spiral Bloom", 6),
            ("Spectrum Starburst", 6),
            ("Feedback Dream", 10),
            ("Vector Echoes", 20),
            ("Liquid Drift", 6),
            ("Dream Wallpaper", 6),
            ("Deep Space Feedback", 16),
            ("Filament", 6),
            ("Lightwell", 6),
            ("Rocky Descent", 6),
            ("Basic Shapes", 6),
            ("Lensfield", 6),
            ("Orbit Loom", 7),
            ("Magnetic Lattice", 7),
            ("Dotwell", 9),
            ("Glasscoil", 9),
            ("Emberflux", 10),
            ("Fractal Mosaic", 18),
            ("Chromatic Contours", 6),
            ("Neon Rain", 6),
            ("Phosphor Waterfall", 16),
            ("Interference Garden", 15),
            ("Radial Machines", 6),
            ("Electric Ink", 6),
            ("Reactive Portrait", 7),
            ("Prism Cathedral", 6),
            ("Laser Rings", 6),
            ("Pixel Cascade", 4),
            ("Particle Ribbons", 9),
        ]
        self.assertEqual([(m["name"], len(m["presets"])) for m in modes], expected)
        for index, mode in enumerate(modes):
            with self.subTest(mode=mode["name"]):
                if index + 1 < len(modes):
                    self.assertRegex(shader, rf"\bid\s*==\s*{index}\b")
                controls = mode["controls"]
                self.assertTrue(1 <= len(controls) <= 8)
                self.assertEqual(len({row[0] for row in controls}), len(controls))
                presets = mode["presets"] + [["Default", mode["color"], [c[3] for c in controls]]]
                self.assertEqual(len({p[0].casefold() for p in presets}), len(presets))
                for label, color, values in presets:
                    self.assertTrue(label.strip())
                    self.assertRegex(color, r"^#[a-fA-F0-9]{6}$")
                    self.assertEqual(len(values), len(controls))
                    for value, (key, low, high, _) in zip(values, controls):
                        self.assertTrue(low <= value <= high and low < high, (label, key, value))


if __name__ == "__main__":
    unittest.main()
