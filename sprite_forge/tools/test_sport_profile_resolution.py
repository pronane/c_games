#!/usr/bin/env python3
"""Self-contained tests for optional sport asset-path injection."""
import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from sforge import sport_profiles as profiles  # noqa: E402


class SportProfileResolutionTests(unittest.TestCase):
    def test_config_defaults_and_precedence(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            config = root / "assets.json"
            config.write_text(json.dumps({"templates": {"hurling": "models/default.glb"},
                                          "motion_models": {"gaelic": "models/player.glb"}}), encoding="utf-8")
            with patch.object(profiles, "ROOT", str(root)), patch.object(profiles, "_ASSET_CONFIG", str(config)):
                with patch.dict(os.environ, {}, clear=True):
                    self.assertEqual(profiles.resolve("hurling")["template_path"], str(root / "models/default.glb"))
                    self.assertEqual(profiles.resolve_asset("gaelic", "motion_models"), str(root / "models/player.glb"))
                    self.assertIsNone(profiles.resolve("aussie")["template_path"])
                with patch.dict(os.environ, {"SPRITE_FORGE_TEMPLATE_HURLING": str(root / "override.glb"),
                                             "SPRITE_FORGE_MOTION_MODEL_GAELIC": str(root / "other.glb")}, clear=True):
                    self.assertEqual(profiles.resolve("hurling")["template_path"], str(root / "override.glb"))
                    self.assertEqual(profiles.resolve("hurling", str(root / "explicit.glb"))["template_path"], str(root / "explicit.glb"))
                    self.assertEqual(profiles.resolve_asset("gaelic", "motion_models"), str(root / "other.glb"))

    def test_missing_or_invalid_config(self):
        with tempfile.TemporaryDirectory() as tmp:
            config = Path(tmp) / "bad.json"
            config.write_text("{broken", encoding="utf-8")
            with patch.object(profiles, "_ASSET_CONFIG", str(config)), patch.dict(os.environ, {}, clear=True):
                self.assertIsNone(profiles.resolve("gaelic")["template_path"])
                self.assertIsNone(profiles.resolve_asset("hurling", "motion_models"))
                config.unlink()
                self.assertIsNone(profiles.resolve("gaelic")["template_path"])
                self.assertEqual(profiles.resolve("gaelic", str(Path(tmp) / "explicit.glb"))["template_path"],
                                 str(Path(tmp) / "explicit.glb"))

    def test_isolated_process_injection(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            forge = root / "standalone" / "sprite_forge"
            package = forge / "sforge"
            package.mkdir(parents=True)
            (package / "__init__.py").write_text("", encoding="utf-8")
            shutil.copyfile(profiles.__file__, package / "sport_profiles.py")
            config = root / "integration.json"
            config.write_text(json.dumps({"templates": {"hurling": "relative/template.glb"}}), encoding="utf-8")
            model, template = root / "player.glb", root / "template.glb"
            model.touch()
            template.touch()
            script = ("import json,sys; sys.path.insert(0,sys.argv[1]); "
                      "from sforge.sport_profiles import resolve,resolve_asset; "
                      "print(json.dumps([resolve('hurling')['template_path'], "
                      "resolve_asset('gaelic','motion_models')]))")
            env = {k: v for k, v in os.environ.items() if not k.startswith("SPRITE_FORGE_")}
            env["SPRITE_FORGE_ASSET_CONFIG"] = str(config)

            def invoke():
                return json.loads(subprocess.check_output([sys.executable, "-I", "-c", script, str(forge)],
                                                          cwd=root, env=env, text=True))

            self.assertEqual(invoke(), [str(root / "standalone" / "relative/template.glb"), None])
            env.update(SPRITE_FORGE_TEMPLATE_HURLING=str(template), SPRITE_FORGE_MOTION_MODEL_GAELIC=str(model))
            self.assertEqual(invoke(), [str(template), str(model)])
            env.pop("SPRITE_FORGE_TEMPLATE_HURLING")
            env.pop("SPRITE_FORGE_MOTION_MODEL_GAELIC")
            config.unlink()
            self.assertEqual(invoke(), [None, None])


if __name__ == "__main__":
    unittest.main()
