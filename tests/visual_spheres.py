"""Verify the Spheres shader dispatch order and all built-in parameter sets."""

import json
import math
import os
import unittest
from pathlib import Path


class CatalogTest(unittest.TestCase):
    @unittest.skipUnless(os.getenv("MATRIX_VISUAL_TEST_IMAGES"), "requires rendered visual test frames")
    def test_back_of_satellite_ring(self):
        # Project the upper part of the ring, where both ends should be
        # visible beyond the disc even though the center is occluded.
        from PIL import Image

        frames = Path(os.environ["MATRIX_VISUAL_TEST_IMAGES"])
        image = Image.open(frames / "spheres8.png").convert("RGB")
        for end in (-1, 1):
            u = .815 * end
            v = math.sqrt(.92**2 - u**2) / 4
            x = math.cos(.38) * u + math.sin(.38) * v
            y = -math.sin(.38) * u + math.cos(.38) * v
            col = round(.5 * (image.width + x * image.height))
            row = round(.5 * (1 - y) * image.height)
            area = image.crop((col - 2, row - 2, col + 3, row + 3))
            self.assertGreater(area.getextrema()[2][1], 90)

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
            ("Marble Madness", 5),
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
