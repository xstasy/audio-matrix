"""Verify the Wire shader dispatch order and all built-in parameter sets."""

import json
import re
import unittest
from pathlib import Path


class CatalogTest(unittest.TestCase):
    def test_wire(self):
        folder = Path(__file__).resolve().parents[1] / "src/panel/visuals"
        modes = json.loads((folder / "wire.json").read_text())
        shader = (folder / "wire.glsl").read_text()
        expected = [
            ("Acoustic Topology", 12),
            ("Waveform Wire", 8),
            ("Loop Wire", 10),
            ("Constellation Lattice", 9),
            ("Spider Wire", 6),
            ("Wire Ripple 2", 12),
            ("Wire Tunnel", 15),
            ("Wire Ripple", 12),
            ("Landscape", 9),
            ("Procedural Landscape", 6),
            ("Terrain Mesh", 14),
            ("Fracture", 6),
            ("Ether Weave", 9),
            ("Sound Brush", 9),
            ("Tricentric", 15),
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
