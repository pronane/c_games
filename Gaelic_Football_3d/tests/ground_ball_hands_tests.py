#!/usr/bin/env python3
"""Rule 1.2 / 4.5: a ball on the ground may not be touched with the hands, except by a goalkeeper in his own small rectangle.

Whole computer matches, everybody near a loose ball posed as the game poses him: no part of a hand is on a ball that is drawn
on the grass. The men fighting for it use their feet, the man who went down with it has it in his arms, and the man who picks
it up does it with his boot. (rules_probe and core_tests hold the rules themselves to it.)

    python3 tests/ground_ball_hands_tests.py ./motion_headless assets/models/gaelic_player.glb"""
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "tools"))
from inspect_hand_grip import bind_rotations            # noqa: E402
from inspect_shorts_skin import load_glb                # noqa: E402

tool, model = sys.argv[1:3]
with tempfile.TemporaryDirectory() as tmp:
    bind = Path(tmp) / "bind"
    bind.write_text(bind_rotations(*load_glb(model)), encoding="utf-8")
    code = subprocess.run([tool, "--ground-hands", model, str(bind), "12"]).returncode
print("ground ball hands: " + ("ok" if code == 0 else "FAILED"))
sys.exit(code)
