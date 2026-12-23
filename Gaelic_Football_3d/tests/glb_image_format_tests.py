#!/usr/bin/env python3
"""Every texture inside the shipped GLBs must be PNG, or raylib 6.x draws players plain white.

raylib 6.x builds without JPEG support by default and then falls back to a white texture
without failing, so nothing else in the suite notices.
"""
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import glb_skin_png as G  # noqa: E402

models = sorted((ROOT / "assets/models").glob("*.glb"))
assert models, "no shipped GLBs found"
total = 0
for path in models:
    doc, blob = G.read_glb(path)
    total += len(doc["images"])
    bad = G.not_png(doc, blob)
    assert not bad, f"{path.name}: not PNG, white on raylib 6.x: {bad}"

# The check must catch JPEG bytes and a JPEG label, separately.
doc, blob = G.read_glb(ROOT / "assets/models/gaelic_ball.glb")
start = doc["bufferViews"][doc["images"][0]["bufferView"]].get("byteOffset", 0)
assert G.not_png(doc, blob[:start] + G.JPEG_MAGIC + blob[start + 3:]) == ["ball_albedo"]
doc["images"][0]["mimeType"] = "image/jpeg"
assert G.not_png(doc, blob) == ["ball_albedo"]

# A file with nothing to convert is left alone.
with tempfile.TemporaryDirectory() as tmp:
    copy = Path(tmp) / "ball.glb"
    copy.write_bytes((ROOT / "assets/models/gaelic_ball.glb").read_bytes())
    assert G.convert(copy, 64, 16) == 0
    assert copy.read_bytes() == (ROOT / "assets/models/gaelic_ball.glb").read_bytes()

print(f"glb image format tests passed: {total} textures in {len(models)} models, all PNG")
