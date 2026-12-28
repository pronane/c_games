import importlib.util
import struct
import tempfile
import unittest
from pathlib import Path

SCRIPT = Path(__file__).resolve().parents[1] / "tools" / "photogrammetry_preflight.py"
SPEC = importlib.util.spec_from_file_location("photogrammetry_preflight", SCRIPT)
PREFLIGHT = importlib.util.module_from_spec(SPEC)
assert SPEC.loader is not None
SPEC.loader.exec_module(PREFLIGHT)


class PhotogrammetryPreflightTests(unittest.TestCase):
    def test_squad_exposes_seventeen_skin_only_primitives(self):
        target = Path(__file__).resolve().parents[1] / "assets" / "hurler_squad.glb"
        report = PREFLIGHT.inspect_target(target)
        self.assertEqual(report["mesh_count"], 66)
        self.assertEqual(report["primitive_count"], 66)
        self.assertEqual(report["uv0_primitive_count"], 66)
        self.assertEqual(report["material_names"], ["body", "kit"] + [f"hero_v{i}_skin" for i in range(15)])
        self.assertEqual(report["dedicated_skin_material_count"], 17)
        self.assertTrue(report["skin_materials_have_uv0"])
        self.assertEqual({p["mesh"] for p in report["skin_primitives"]},
                         {f"v{i}_skin" for i in range(17)})

    def test_rights_declarations_are_required_and_digest_shaped(self):
        problems = PREFLIGHT.check_rights({"rights": {"status": "cleared"}})
        self.assertTrue(any("consent_evidence_sha256" in problem for problem in problems))
        self.assertTrue(any("permission_evidence_sha256" in problem for problem in problems))
        self.assertTrue(any("license_or_permission" in problem for problem in problems))

    def test_package_path_cannot_escape_package_root(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            with self.assertRaises(PREFLIGHT.PreflightError):
                PREFLIGHT.safe_local_path(root, "../outside.glb")

    def test_png_dimensions_are_read_from_header(self):
        png = b"\x89PNG\r\n\x1a\n" + struct.pack(">I", 13) + b"IHDR" + struct.pack(">II", 2048, 1024)
        self.assertEqual(PREFLIGHT.image_dimensions(png, "fixture.png"), (2048, 1024, "PNG"))

    def test_invalid_glb_is_rejected(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "bad.glb"
            path.write_bytes(b"not a GLB")
            with self.assertRaises(PREFLIGHT.PreflightError):
                PREFLIGHT.parse_glb(path)


if __name__ == "__main__":
    unittest.main()
