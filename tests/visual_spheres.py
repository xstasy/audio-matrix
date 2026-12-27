"""Verify the Spheres shader dispatch order and all built-in parameter sets."""

import json
import re
import unittest
from pathlib import Path


class CatalogTest(unittest.TestCase):
    def test_spheres(self):
        folder = Path(__file__).resolve().parents[1] / "src/panel/visuals"
        modes = json.loads((folder / "spheres.json").read_text())
        shader = (folder / "spheres.glsl").read_text()
        expected = [
            ("Neon Orb", 25),
            ("Spectrum Sphere", 4),
            ("Angry Sphere", 9),
            ("Displaced Sphere", 9),
            ("Distorted", 2),
            ("Marble Madness", 6),
            ("Perlin Orb", 6),
            ("Orbital Blob", 5),
            ("Thats No Moon", 9),
            ("Circle Wave", 9),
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
