import tempfile
import unittest
from pathlib import Path

from tools.package_desktop import REQUIRED_ASSETS, ROOT, runtime_asset_files, write_speed_test


class DesktopPackageTests(unittest.TestCase):
    def test_release_asset_inventory_keeps_hurling_runtime_assets(self):
        assets = runtime_asset_files(ROOT / "assets")
        relative = {path.relative_to(ROOT).as_posix() for path in assets}
        self.assertTrue(set(REQUIRED_ASSETS).issubset(relative))
        self.assertIn("assets/hurler_squad.glb", relative)
        self.assertIn("assets/sliotar.glb", relative)
        self.assertIn("assets/textures/turf_normal.png", relative)
        self.assertIn("assets/input/gamecontrollerdb.txt", relative)

    def test_only_root_animation_preview_sheets_are_excluded(self):
        assets = runtime_asset_files(ROOT / "assets")
        relative = {path.relative_to(ROOT).as_posix() for path in assets}
        excluded = [
            path for path in (ROOT / "assets").glob("clip_*.png")
        ]
        self.assertTrue(excluded)
        self.assertTrue(all(path.relative_to(ROOT).as_posix() not in relative for path in excluded))
        self.assertIn("assets/textures/kit_home.png", relative)
        self.assertIn("assets/hurler_squad.motion.json", relative)

    def test_speed_test_runs_both_graphics_settings(self):
        for target in ("windows-x64", "linux-x64"):
            with tempfile.TemporaryDirectory() as folder:
                text = (Path(folder) / write_speed_test(Path(folder), target)).read_text(encoding="utf-8")
            self.assertIn("--tier=laptop", text)
            self.assertIn("--tier=broadcast", text)
            self.assertEqual(text.count("--bench-report"), 2)


if __name__ == "__main__":
    unittest.main()
