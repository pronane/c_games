import importlib.util
import json
import struct
from pathlib import Path
import tempfile
import unittest

ROOT = Path(__file__).parents[3]
spec = importlib.util.spec_from_file_location("ball_assets", Path(__file__).parents[1] / "ball_assets.py")
m = importlib.util.module_from_spec(spec)
spec.loader.exec_module(m)

AUSSIE_GLB = ROOT / "aussies_rules_3d/public/assets/ball.glb"
GAELIC_GLB = ROOT / "Gaelic_Football_3d/assets/models/gaelic_ball.glb"
AUSSIE_PROFILE = ROOT / "shared/sports_core/params/ball_aussie_oval.txt"
GAELIC_HEADER = ROOT / "Gaelic_Football_3d/src/game.h"


def glb(primitives, textures=0):
    """A GLB with one node and one mesh, enough for the measurement to read.

    Only accessor min/max and material factors matter to the contract, so no vertex
    data is written: this fixture is about the shape a mesh declares, not its pixels.
    """
    accessors, materials, meshes_primitives = [], [], []
    for index, primitive in enumerate(primitives):
        half = [size / 2 for size in primitive["size"]]
        accessors.append(
            {
                "count": primitive.get("vertices", 100),
                "min": [-half[0], -half[1], -half[2]],
                "max": list(half),
                "type": "VEC3",
                "componentType": 5126,
            }
        )
        pbr = {}
        if primitive.get("colour") is not None:
            pbr["baseColorFactor"] = list(primitive["colour"])
        if primitive.get("textured"):
            pbr["baseColorTexture"] = {"index": 0}
        materials.append({"name": primitive["material"], "pbrMetallicRoughness": pbr})
        meshes_primitives.append({"attributes": {"POSITION": index}, "material": index})
    if textures:
        materials[0]["pbrMetallicRoughness"].setdefault("baseColorTexture", {"index": 0})
    document = {
        "asset": {"version": "2.0"},
        "scene": 0,
        "scenes": [{"nodes": [0]}],
        "nodes": [{"name": "ball", "mesh": 0}],
        "meshes": [{"primitives": meshes_primitives}],
        "materials": materials,
        "accessors": accessors,
        "textures": [{"source": 0}] * textures,
    }
    chunk = json.dumps(document).encode()
    chunk += b" " * ((4 - len(chunk) % 4) % 4)
    total = 12 + 8 + len(chunk)
    return struct.pack("<III", 0x46546C67, 2, total) + struct.pack("<II", len(chunk), 0x4E4F534A) + chunk


class BallAssetTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        self.profile = m.read_key_values(AUSSIE_PROFILE)
        self.render = m.read_render(ROOT / m.AUSSIE_RENDER)
        self.gaelic_radius = m.read_gaelic_radius(GAELIC_HEADER)

    def write(self, name, data):
        path = self.root / name
        path.write_bytes(data)
        return path

    def test_the_shipped_balls_satisfy_the_contract(self):
        oval_v, oval_f = m.check_oval(m.measure(str(AUSSIE_GLB)), self.profile, self.render)
        round_v, round_f = m.check_round(m.measure(str(GAELIC_GLB)), self.gaelic_radius)
        self.assertEqual(oval_v + round_v + m.check_apart(oval_f, round_f), [])
        # The numbers this contract exists to keep honest, pinned so a change to
        # either asset or either profile shows up as a diff and not as a surprise.
        self.assertAlmostEqual(oval_f["drawn_length_m"], 0.2755, places=4)
        self.assertAlmostEqual(oval_f["drawn_ratio"], 1.648, places=3)
        self.assertAlmostEqual(round_f["drawn_diameter_m"], 0.22, places=4)

    def test_a_sphere_cannot_stand_in_for_the_sherrin(self):
        # The bug that opened #694: the AFL ball rendered round. Nothing in the repo
        # read the mesh, so nothing noticed. This is what notices.
        path = self.write("sphere.glb", glb([{"material": "leather", "size": (1.45, 1.45, 1.45), "colour": (0.42, 0.1, 0.07)},
                                             {"material": "seam", "size": (1.5, 1.5, 1.5), "colour": (0.3, 0.07, 0.05)}]))
        violations, facts = m.check_oval(m.measure(str(path)), self.profile, self.render)
        self.assertEqual(facts["drawn_ratio"], 1.0)
        self.assertTrue(any("axis_ratio" in v for v in violations), violations)
        self.assertTrue(any("not oval" in v for v in violations), violations)

    def test_the_sherrin_cannot_stand_in_for_the_gaelic_ball(self):
        violations, facts = m.check_round(m.measure(str(AUSSIE_GLB)), self.gaelic_radius)
        self.assertGreater(facts["drawn_ratio"], 1.05)
        self.assertTrue(any("not round" in v for v in violations), violations)
        self.assertTrue(any("diameter" in v for v in violations), violations)

    def test_a_flat_one_colour_round_ball_fails(self):
        path = self.write("flat.glb", glb([{"material": "gaelic_leather", "size": (0.22, 0.22, 0.22), "colour": (0.95, 0.94, 0.90)}]))
        violations, _ = m.check_round(m.measure(str(path)), self.gaelic_radius)
        self.assertTrue(any("flat colour" in v for v in violations), violations)

    def test_the_render_scale_has_to_match_the_profile(self):
        # A ball drawn at twice the size is as wrong as a ball drawn round, and it is
        # the sort of thing a scale constant changes quietly.
        doubled = dict(self.render, scale=self.render["scale"] * 2)
        violations, facts = m.check_oval(m.measure(str(AUSSIE_GLB)), self.profile, doubled)
        self.assertTrue(any("world length" in v for v in violations), violations)
        self.assertAlmostEqual(facts["drawn_length_m"], 0.551, places=2)

    def test_a_proud_seam_does_not_make_the_body_fat(self):
        # Measured on the body primitive, so a band that stands proud of the leather
        # is a surface feature and not a fourth dimension of the ball.
        body = {"material": "leather", "size": (1.45, 0.88, 0.88), "colour": (0.42, 0.1, 0.07), "vertices": 2496}
        seam = {"material": "seam", "size": (0.92, 1.02, 0.918), "colour": (0.3, 0.07, 0.05), "vertices": 336}
        path = self.write("oval.glb", glb([body, seam]))
        violations, facts = m.check_oval(m.measure(str(path)), self.profile, self.render)
        self.assertEqual(violations, [])
        self.assertEqual(facts["body_material"], "leather")
        self.assertAlmostEqual(facts["drawn_ratio"], 1.648, places=3)
        self.assertGreater(facts["accents"][0]["proud_of_body"], 1.1)

    def test_the_two_silhouettes_have_to_stay_apart(self):
        violations = m.check_apart(
            {"drawn_ratio": 1.2}, {"drawn_ratio": 1.0}
        )
        self.assertTrue(any("apart" in v for v in violations), violations)
        self.assertEqual(m.check_apart({"drawn_ratio": 1.65}, {"drawn_ratio": 1.0}), [])

    def test_it_reports_rather_than_crashes_on_a_bad_file(self):
        path = self.write("broken.glb", b"not a glb at all")
        with self.assertRaises(ValueError):
            m.measure(str(path))


if __name__ == "__main__":
    unittest.main()
