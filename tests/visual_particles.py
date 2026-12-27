"""Verify the Particles shader dispatch order and all built-in parameter sets."""

import json
import re
import unittest
from pathlib import Path


class CatalogTest(unittest.TestCase):
    def test_particles(self):
        folder = Path(__file__).resolve().parents[1] / "src/panel/visuals"
        modes = json.loads((folder / "particles.json").read_text())
        shader = (folder / "particles.glsl").read_text()
        expected = [
            ("Model Pulse", 19),
            ("Ring Master", 12),
            ("Particle Equalizer", 14),
            ("Particle Burst", 6),
            ("Man In White", 5),
            ("Flying Equations", 9),
            ("Spirals", 9),
            ("Fireworks", 6),
            ("Phase Flow", 11),
            ("John Whitney", 8),
            ("Parametric Surfaces", 12),
            ("Morphing Particles", 6),
            ("Particle Man", 12),
            ("Shape Morph", 4),
            ("Particulate Matter", 6),
            ("Fluidic Balls", 5),
            ("Wave Grid", 6),
            ("Tube Trails", 6),
            ("White Holes", 15),
            ("Silk", 18),
            ("Trails", 6),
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
