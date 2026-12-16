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
SLIOTAR_GLB = ROOT / "Hurling_3d/assets/sliotar.glb"
HURLING_HEADER = ROOT / "Hurling_3d/src/game.h"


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
        self.hurling_radius = m.read_ball_rest(HURLING_HEADER)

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
        self.assertAlmostEqual(oval_f["drawn_length_m"], 0.2800, places=4)
        self.assertAlmostEqual(oval_f["drawn_minor_m"], 0.1750, places=4)
        self.assertAlmostEqual(oval_f["drawn_ratio"], 1.600, places=3)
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
        self.assertAlmostEqual(facts["drawn_length_m"], 0.560, places=2)

    def test_a_proud_seam_does_not_make_the_body_fat(self):
        # Measured on the body primitive, so a band that stands proud of the leather
        # is a surface feature and not a fourth dimension of the ball.
        body = {"material": "leather", "size": (0.280, 0.175, 0.175), "colour": (0.64, 0.13, 0.09), "vertices": 1353}
        # Thin enough that its bounding volume stays under the leather, and tall
        # enough on Y to stand proud of it. A fat box would be measured as the body.
        seam = {"material": "seam", "size": (0.20, 0.20, 0.02), "colour": (0.16, 0.04, 0.04), "vertices": 232}
        path = self.write("oval.glb", glb([body, seam]))
        violations, facts = m.check_oval(m.measure(str(path)), self.profile, self.render)
        self.assertEqual(violations, [])
        self.assertEqual(facts["body_material"], "leather")
        self.assertAlmostEqual(facts["drawn_ratio"], 1.600, places=3)
        self.assertGreater(facts["accents"][0]["proud_of_body"], 1.1)

    def test_the_two_silhouettes_have_to_stay_apart(self):
        violations = m.check_apart(
            {"drawn_ratio": 1.2}, {"drawn_ratio": 1.0}
        )
        self.assertTrue(any("apart" in v for v in violations), violations)
        self.assertEqual(m.check_apart({"drawn_ratio": 1.65}, {"drawn_ratio": 1.0}), [])


    # ---------------------------------------------------------------- sliotar (#704)

    def sliotar_glb(self, body_size=(0.073, 0.073, 0.073), seam_size=(0.0782, 0.0052, 0.0782),
                    seam_colour=(0.62, 0.11, 0.10)):
        return glb([
            {"material": "leather", "size": body_size, "colour": (0.933, 0.910, 0.839), "vertices": 1617},
            {"material": "seam", "size": seam_size, "colour": seam_colour, "vertices": 1261},
        ])

    def test_the_shipped_sliotar_satisfies_the_contract(self):
        # The Hurling game looked for assets/sliotar.glb and never found it, so for the
        # whole life of the project it drew a plain sphere - and nothing measured the
        # file that was never there. These are the numbers it has now.
        violations, facts = m.check_sliotar(m.measure(str(SLIOTAR_GLB)), self.hurling_radius)
        self.assertEqual(violations, [])
        self.assertAlmostEqual(facts["drawn_diameter_m"], 0.0730, places=4)
        self.assertAlmostEqual(facts["drawn_ratio"], 1.0, places=3)
        self.assertAlmostEqual(facts["seam"]["width_mm"], 5.2, places=2)
        self.assertAlmostEqual(facts["seam"]["proud_of_body"], 1.071, places=3)
        # The number that keeps the claim honest: the seam reads at arm's length and
        # not at the distance a hurling ball is normally seen from.
        self.assertGreaterEqual(facts["seam"]["pixels_at_3m"], 1.5)
        self.assertLess(facts["seam"]["pixels_at_10m"], 1.0)

    def test_a_sliotar_with_no_seam_is_a_plain_ball(self):
        path = self.write("plain.glb", glb([{"material": "leather", "size": (0.073, 0.073, 0.073),
                                             "colour": (0.933, 0.910, 0.839)}]))
        violations, facts = m.check_sliotar(m.measure(str(path)), self.hurling_radius)
        self.assertIsNone(facts["seam"])
        self.assertTrue(any("no seam" in v for v in violations), violations)

    def test_a_seam_the_same_colour_as_the_leather_does_not_read(self):
        # Stitching the same colour as the ball is a seam you cannot see, which is the
        # state this slice found the hurling ball in (a plain sphere with no seam at all).
        path = self.write("painted.glb", self.sliotar_glb(seam_colour=(0.90, 0.88, 0.81)))
        violations, facts = m.check_sliotar(m.measure(str(path)), self.hurling_radius)
        self.assertIsNone(facts["seam"])
        self.assertTrue(any("no seam" in v for v in violations), violations)

    def test_a_seam_that_sits_flat_on_the_leather_does_not_read(self):
        path = self.write("flat.glb", self.sliotar_glb(seam_size=(0.073, 0.0052, 0.073)))
        violations, facts = m.check_sliotar(m.measure(str(path)), self.hurling_radius)
        self.assertAlmostEqual(facts["seam"]["proud_of_body"], 1.0, places=3)
        self.assertTrue(any("stands only" in v for v in violations), violations)

    def test_a_seam_too_thin_to_be_a_line_is_caught(self):
        # Half a millimetre of stitching is 0.18 px at three metres: present in the file,
        # invisible on the screen, and exactly the kind of thing an asset can hide.
        path = self.write("thin.glb", self.sliotar_glb(seam_size=(0.0782, 0.0005, 0.0782)))
        violations, _ = m.check_sliotar(m.measure(str(path)), self.hurling_radius)
        self.assertTrue(any("under the" in v for v in violations), violations)

    def test_the_sliotar_is_played_at_the_games_size(self):
        path = self.write("big.glb", self.sliotar_glb(body_size=(0.146, 0.146, 0.146)))
        violations, _ = m.check_sliotar(m.measure(str(path)), self.hurling_radius)
        self.assertTrue(any("diameter" in v for v in violations), violations)

    def test_the_sliotar_cannot_stand_in_for_either_football(self):
        sliotar = m.measure(str(SLIOTAR_GLB))
        round_v, _ = m.check_round(sliotar, self.gaelic_radius)
        self.assertTrue(any("diameter" in v for v in round_v), round_v)
        oval_v, oval_f = m.check_oval(sliotar, self.profile, self.render)
        self.assertEqual(oval_f["drawn_ratio"], 1.0)
        self.assertTrue(any("axis_ratio" in v for v in oval_v), oval_v)

    def test_two_round_balls_have_to_be_different_sizes(self):
        # A sliotar and a Gaelic football are both spheres, so size is the only thing
        # telling them apart - which it does by three times, and has to keep doing.
        _, round_f = m.check_round(m.measure(str(GAELIC_GLB)), self.gaelic_radius)
        _, sliotar_f = m.check_sliotar(m.measure(str(SLIOTAR_GLB)), self.hurling_radius)
        self.assertEqual(m.check_apart({"drawn_ratio": 1.648}, round_f, sliotar_f), [])
        same_size = dict(sliotar_f, drawn_diameter_m=round_f["drawn_diameter_m"])
        violations = m.check_apart({"drawn_ratio": 1.648}, round_f, same_size)
        self.assertTrue(any("apart" in v or "only" in v for v in violations), violations)

    def test_the_seam_pixel_summary_is_geometry_not_a_guess(self):
        # Two pixels on a 720-line frame at 36 degrees: the maths has to be the maths.
        self.assertAlmostEqual(m.pixels_for(0.0052, 3.0), 1.920, places=3)
        self.assertGreater(m.pixels_for(0.0052, 2.0), m.pixels_for(0.0052, 4.0))
        self.assertAlmostEqual(m.readable_distance(0.0052, m.pixels_for(0.0052, 2.0)), 2.0, places=6)

    def test_it_reports_rather_than_crashes_on_a_bad_file(self):
        path = self.write("broken.glb", b"not a glb at all")
        with self.assertRaises(ValueError):
            m.measure(str(path))


if __name__ == "__main__":
    unittest.main()
