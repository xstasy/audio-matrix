"""Check catalog order, settings, bundled looks and shader portability."""
import json
import math
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1] / "src" / "panel" / "visuals"
GROUPS = {
    "organic": ["Biojelly", "Medusae", "Birds", "Pelagia", "Fish Impressions",
                "Jellyfish", "T-Rex"],
    "simulation": ["Explosions", "Smoke Simulation", "Fireball", "Water Ball", "Plasma Disk",
                   "Plasma Ball", "Water Floor", "Knick Knack", "Lava Lamp",
                   "Fluid Simulation", "Fire Simulation", "Fluid and Particles",
                   "Splish Splash", "Gold Rivers"],
    "space": ["Binary System", "Warp Tunnel", "Galaxy", "Supernova", "Protostar",
              "Planetesimal", "Planetoidal Life", "Binary Star", "Big Bang Theory",
              "Singularity", "Super Black Hole", "Planetary Accretion", "Solar System",
              "Wrinkle In Time", "Wormhole", "Data Globe", "Audio Earth"],
    "creative": ["Dance Floor", "Sky Toasters", "Crystal Bundles", "Silicon City",
                 "Piano Fall", "Manifold Machine", "Prismatic Tetrahedra", "The Bit",
                 "Reflection Tree", "Audio Torus", "Mandelbrot", "Electric Waves",
                 "Poly Sonic", "Angular CRT", "Rorschach Test", "Ready Player One",
                 "Post Impressionist", "Audioreactive Logo", "Laser Show", "Pillarfall",
                 "Radial Atlas", "Data Flow", "Liquid Voxels", "Lemmings",
                 "Torus Displacement", "DVD Screensaver", "Geometric Tunnel", "Intergalactic"],
    "backgrounds": ["Flight of the Navigator", "Ring of Fire", "Background Discs",
                    "Dot Matrix", "Event Horizon", "Glitter", "Geometric Cave",
                    "Background Reactor", "Background Cylinders", "Cubic Debris",
                    "Volumetric Light", "Background Liquid"],
}


class VisualWorlds(unittest.TestCase):
    def test_catalog(self):
        names = set()
        for category, order in GROUPS.items():
            modes = json.loads((ROOT / f"{category}.json").read_text())
            self.assertEqual([m["name"] for m in modes], order)
            for mode in modes:
                with self.subTest(category=category, name=mode["name"]):
                    self.assertNotIn(mode["name"], names)
                    names.add(mode["name"])
                    controls = mode["controls"]
                    self.assertTrue(1 <= len(controls) <= 16)
                    self.assertEqual(len({c[0] for c in controls}), len(controls))
                    for label, low, high, value, *options in controls:
                        if options:
                            self.assertEqual(len(options), 1)
                            self.assertEqual(low, 0)
                            self.assertEqual(len(options[0]), high + 1)
                            self.assertEqual(len(set(options[0])), len(options[0]))
                        self.assertTrue(label.strip())
                        self.assertLess(low, high)
                        self.assertTrue(all(map(math.isfinite, (low, high, value))))
                        self.assertTrue(low <= value <= high)
                    presets = [["Default", mode["color"], [p[3] for p in controls]], *mode["presets"]]
                    self.assertGreaterEqual(len(presets), 4)
                    self.assertEqual(len({p[0] for p in presets}), len(presets))
                    self.assertEqual(len({tuple(p[2]) for p in presets}), len(presets))
                    for label, color, values, *text in presets:
                        if text:
                            self.assertIn("text", mode)
                            self.assertEqual(len(text), 1)
                            self.assertTrue(0 < len(text[0]) <= 120)
                        self.assertRegex(color, r"^#[a-fA-F0-9]{6}$")
                        self.assertTrue(label.strip())
                        self.assertIsNone(re.search(r"arcade|game|midi|high score", label, re.I))
                        self.assertEqual(len(controls), len(values))
                        for (_, low, high, _, *options), value in zip(controls, values):
                            if options:
                                self.assertEqual(value, int(value))
                            self.assertTrue(low <= value <= high, label)

    def test_disc_lag(self):
        modes = json.loads((ROOT / "backgrounds.json").read_text())
        discs = next(m for m in modes if m["name"] == "Background Discs")
        rings, lag = discs["controls"][0], discs["controls"][5]
        self.assertEqual(lag[1], 0)
        self.assertLessEqual((rings[2] - 1) * lag[2] * .03, 127)
        self.assertIn(0, {p[2][5] for p in discs["presets"]})
        self.assertNotIn("text", discs)

    def test_piano_trails(self):
        modes = json.loads((ROOT / "creative.json").read_text())
        piano = next(m for m in modes if m["name"] == "Piano Fall")
        self.assertNotIn("text", piano)
        self.assertEqual({p[2][5] for p in piano["presets"]}, {0, 1})
        self.assertEqual(piano["controls"][5][4], ["Rise", "Fall"])

    def test_organic_looks(self):
        modes = json.loads((ROOT / "organic.json").read_text())
        looks = {m["name"]: {p[0] for p in m["presets"]} for m in modes}
        self.assertTrue({"Swallows", "Dusk Starlings"} <= looks["Birds"])
        self.assertTrue({"3D Ascii World", "3D Thermal Bands"} <= looks["Biojelly"])
        self.assertTrue({"Open Sea", "Comb Garden", "3D Kanji World"} <= looks["Pelagia"])
        self.assertTrue({"Word Play", "Bait Ball"} <= looks["Fish Impressions"])

    def test_simulation_looks(self):
        modes = json.loads((ROOT / "simulation.json").read_text())
        looks = {m["name"]: {p[0] for p in m["presets"]} for m in modes}
        self.assertTrue({"Slow Iron", "Violet Combustion"} <= looks["Explosions"])
        self.assertTrue({"Spectrum Bars", "Circular Glow", "Dual Mode"} <= looks["Smoke Simulation"])

    def test_space_looks(self):
        modes = json.loads((ROOT / "space.json").read_text())
        looks = {m["name"]: {p[0] for p in m["presets"]} for m in modes}
        self.assertTrue({"Tendrils"} <= looks["Planetoidal Life"])
        self.assertTrue({"Deep Ocean", "Solar Storm", "Neon City", "Frozen Tundra"} <= looks["Audio Earth"])

    def test_backgrounds_looks(self):
        modes = json.loads((ROOT / "backgrounds.json").read_text())
        looks = {m["name"]: {p[0] for p in m["presets"]} for m in modes}
        self.assertTrue({"Club Pulse", "Solar Flare", "Monolith", "Ember Fold"} <= looks["Dot Matrix"])

    def test_creative_looks(self):
        modes = json.loads((ROOT / "creative.json").read_text())
        looks = {m["name"]: {p[0] for p in m["presets"]} for m in modes}
        self.assertTrue({"Locked Cross", "Triangle Cluster", "Bass Cube"} <= looks["Crystal Bundles"])
        self.assertTrue({"Graphite", "Phosphor", "Wafer Stack"} <= looks["Silicon City"])
        self.assertTrue({"Ember Relay", "Cobalt Machine"} <= looks["The Bit"])
        self.assertTrue({"Seahorse Filigree", "Julia Morphing", "Lacewing"} <= looks["Mandelbrot"])
        self.assertTrue({"Ink Paper", "Industrial", "Lucid"} <= looks["Rorschach Test"])
        self.assertTrue({"Clock Bounce"} <= looks["DVD Screensaver"])

    def test_chart_layouts(self):
        modes = json.loads((ROOT / "creative.json").read_text())
        for name in ("Radial Atlas", "Data Flow"):
            mode = next(m for m in modes if m["name"] == name)
            choices = mode["controls"][5][4]
            selected = {p[2][5] for p in mode["presets"]}
            self.assertEqual(selected, set(range(len(choices))))

    def test_qsb(self):
        baker = shutil.which("qsb") or "/usr/lib/qt6/bin/qsb"
        if not Path(baker).is_file():
            self.skipTest("Qt shader baker unavailable")
        with tempfile.TemporaryDirectory() as path:
            for category in GROUPS:
                with self.subTest(category=category):
                    shader = Path(path, f"{category}.frag")
                    package = shader.with_suffix(".qsb")
                    shader.write_text("\n".join((ROOT / f"{part}.glsl").read_text()
                                                for part in ("header", category, "footer")))
                    subprocess.run([baker, "--glsl", "330,300 es", "-o", package, shader],
                                   check=True)
                    self.assertGreater(package.stat().st_size, 0)


if __name__ == "__main__":
    unittest.main()
