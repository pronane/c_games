#!/usr/bin/env python3
"""Check that the foot probe can find a foot vertex in every squad look (#visual-ab / #jog-ab).

visual-ab and jog-ab failed for weeks with "foot probe never sampled a posed mesh": the probe in
main.c looked only at the first mesh of the carrier's look, which is the body part, and that part
carries foot_l at weight 0.035 - below the 0.2 the picker required. The boot part carries it at
1.000. These tests read the shipped GLB and the parts map so a future export cannot quietly break
the probe again.
"""

import json
import struct
import unittest
from pathlib import Path

GAME = Path(__file__).resolve().parents[1]
MODEL = GAME / "assets/models/gaelic_player.glb"
PARTS = GAME / "assets/models/gaelic_player.parts"
MAIN_C = GAME / "src/main.c"

COMPONENT = {5120: ("b", 1), 5121: ("B", 1), 5122: ("h", 2), 5123: ("H", 2), 5125: ("I", 4), 5126: ("f", 4)}
COUNT = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}
MIN_WEIGHT = 0.2


def load_model():
    data = MODEL.read_bytes()
    size, _ = struct.unpack_from("<II", data, 12)
    doc = json.loads(data[20:20 + size])
    offset = 20 + size
    blob_size, _ = struct.unpack_from("<II", data, offset)
    return doc, data[offset + 8: offset + 8 + blob_size]


def read_accessor(doc, blob, index):
    accessor = doc["accessors"][index]
    view = doc["bufferViews"][accessor["bufferView"]]
    fmt, size = COMPONENT[accessor["componentType"]]
    width = COUNT[accessor["type"]]
    base = view.get("byteOffset", 0) + accessor.get("byteOffset", 0)
    stride = view.get("byteStride") or size * width
    return [struct.unpack_from("<" + fmt * width, blob, base + i * stride) for i in range(accessor["count"])]


def looks():
    """look index -> (first mesh, mesh count) from the parts map."""
    out = {}
    for line in PARTS.read_text(encoding="utf-8").splitlines():
        if not line.strip() or line.lstrip().startswith("#"):
            continue
        mesh, look, _role = line.split()
        first = out.get(int(look), (int(mesh), 0))[0]
        out[int(look)] = (first, int(mesh) - first + 1)
    return out


class FootProbeModel(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.doc, cls.blob = load_model()
        cls.looks = looks()
        joints = cls.doc["skins"][0]["joints"]
        names = [cls.doc["nodes"][j].get("name", "") for j in joints]
        cls.feet = {name: i for i, name in enumerate(names) if name in ("foot_l", "foot_r")}
        # Highest foot weight per (mesh, foot joint), computed exactly as pickFootProbe does.
        cls.best = {}
        for index, mesh in enumerate(cls.doc["meshes"]):
            for primitive in mesh["primitives"]:
                attributes = primitive["attributes"]
                if "JOINTS_0" not in attributes or "WEIGHTS_0" not in attributes:
                    continue
                ids = read_accessor(cls.doc, cls.blob, attributes["JOINTS_0"])
                weights = read_accessor(cls.doc, cls.blob, attributes["WEIGHTS_0"])
                for joints4, weights4 in zip(ids, weights):
                    for k in range(4):
                        if joints4[k] not in cls.feet.values():
                            continue
                        key = (index, joints4[k])
                        cls.best[key] = max(cls.best.get(key, 0.0), weights4[k])

    def test_the_model_has_both_feet(self):
        self.assertEqual(set(self.feet), {"foot_l", "foot_r"})

    def test_every_look_has_a_usable_foot_vertex(self):
        for look, (first, count) in sorted(self.looks.items()):
            for name, joint in self.feet.items():
                best = max((w for (mesh, j), w in self.best.items()
                            if j == joint and first <= mesh < first + count), default=0.0)
                self.assertGreaterEqual(best, MIN_WEIGHT,
                                        f"look {look} (meshes {first}..{first + count - 1}) has no "
                                        f"{name} vertex above {MIN_WEIGHT} (best {best:.3f})")

    def test_the_carrier_look_is_the_one_the_probe_uses(self):
        # main.c probes character 9, whose look is lookOf(): (9*7+3) % the players' looks (umpires' coats come last).
        coats = sum(line.split()[-1] == "coat" for line in PARTS.read_text(encoding="utf-8").splitlines() if not line.startswith("#"))
        carrier = (9 * 7 + 3) % (len(self.looks) - coats)
        self.assertIn(carrier, self.looks)

    def test_the_probe_spans_the_whole_look(self):
        # The bug was searching one mesh. The picker must walk the look's meshes.
        source = MAIN_C.read_text(encoding="utf-8")
        self.assertIn("lookCount[probeLook]", source)
        self.assertIn("first + lookCount[probeLook]", source)


if __name__ == "__main__":
    unittest.main(verbosity=2)
