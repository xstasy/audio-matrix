"""Check the editable text catalog, preset ranges and Qt shader targets."""

import json
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1] / "src/panel/visuals"
SCENES = [
    ("Speech", "speech", 30), ("Type Stack", "typeStack", 11),
    ("Data Tunnel", "dataTunnel", 6), ("Text Particles", "textParticles", 4),
    ("Text Rays", "textRays", 4), ("Text Effects", "textEffects", 4),
]


class TextVisuals(unittest.TestCase):
    def test_catalog(self):
        modes = json.loads((ROOT / "text.json").read_text())
        self.assertEqual([m["name"] for m in modes], [name for name, _, _ in SCENES])
        for mode, (name, _, count) in zip(modes, SCENES):
            with self.subTest(scene=name):
                self.assertTrue(0 < len(mode["text"].strip()) <= 120)
                controls = mode["controls"]
                self.assertEqual(len(controls), 8)
                self.assertEqual(len({c[0] for c in controls}), len(controls))
                self.assertEqual(len(mode["presets"]), count)
                presets = [["Default", mode["color"], [c[3] for c in controls]], *mode["presets"]]
                self.assertEqual(len({p[0].lower() for p in presets}), len(presets))
                self.assertEqual(len({tuple(p[2]) for p in presets}), len(presets))
                for label, color, values in presets:
                    self.assertTrue(label.strip())
                    self.assertRegex(color, r"^#[A-Fa-f0-9]{6}$")
                    self.assertEqual(len(values), len(controls))
                    for (field, low, high, _, *options), value in zip(controls, values):
                        self.assertTrue(low < high and low <= value <= high, (label, field))
                        if field in {"Style", "Reveal", "Arrangement", "Characters", "Keep front readable",
                                     "Write-on", "Effect", "Decoration", "Background"}:
                            self.assertEqual(len(options), 1)
                            self.assertEqual(len(options[0]), high + 1)
                            self.assertEqual(len(set(options[0])), high + 1)
                            self.assertTrue(options[0][value])

    def test_dispatch_and_controls(self):
        shader = (ROOT / "text.glsl").read_text()
        dispatch = shader.split("vec3 scene(")[1]
        for index, (_, function, _) in enumerate(SCENES):
            prefix = f"if(id=={index}) " if index < len(SCENES) - 1 else ""
            self.assertIn(f"{prefix}return {function}(p);", dispatch)
            body = shader.split(f"vec3 {function}(")[1].split("\n}")[0]
            self.assertEqual({int(n) for n in re.findall(r"param\((\d+)\)", body)}, set(range(8)))

    def test_bake(self):
        baker = shutil.which("qsb") or "/usr/lib/qt6/bin/qsb"
        if not Path(baker).is_file():
            self.skipTest("Qt shader baker unavailable")
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp) / "text.frag"
            output = source.with_suffix(".qsb")
            source.write_text("\n".join((ROOT / f"{name}.glsl").read_text()
                                        for name in ("header", "text", "footer")))
            subprocess.run([baker, "--glsl", "330,300 es", "-o", output, source], check=True)
            self.assertGreater(output.stat().st_size, 0)


if __name__ == "__main__":
    unittest.main()
