"""Verify the Lines shader dispatch order and all built-in parameter sets."""

import json
import re
import unittest
from pathlib import Path


class CatalogTest(unittest.TestCase):
    def test_lines(self):
        folder = Path(__file__).resolve().parents[1] / "src/panel/visuals"
        modes = json.loads((folder / "lines.json").read_text())
        shader = (folder / "lines.glsl").read_text()
        expected = [
            ("Chevron Flow", 18),
            ("Vortex Tunnel", 8),
            ("Flow Lines", 9),
            ("Ridge Lines", 6),
            ("Beam Wall", 6),
            ("Lissajous", 12),
            ("Line Dance", 9),
            ("Concentric Rings", 9),
            ("Resonate", 11),
            ("Nexus Lattice", 9),
            ("Line Morph", 6),
            ("Line Weave", 12),
            ("Linear Chaos", 6),
            ("Linear Music", 6),
            ("Node Nebula", 6),
            ("Lumin Thread", 12),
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
