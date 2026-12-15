#!/usr/bin/env python3
"""#825 pre-match settings screen contract tests (source-level).

Acceptance: the settings screen is operable with the pad only - no setting
requires a keyboard - and the values are echoed on the pause screen and in
saved match summaries. main.c is a raylib frontend, so the contract is
enforced the same way as docs_contract_tests.py: on the source text.
"""

import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
MAIN = (ROOT / "Hurling_3d" / "src" / "main.c").read_text(encoding="utf-8", errors="replace")

failures = []


def check(name, ok, detail=""):
    tag = "ok  " if ok else "FAIL"
    print(f"  {tag} {name}" + (f" - {detail}" if detail and not ok else ""))
    if not ok:
        failures.append(name)


print("hurling settings screen contract (#825):")

# The screen exists and is reachable pre-match (ST_SETTINGS from the menu).
check("ST_SETTINGS screen state exists", "ST_SETTINGS" in MAIN)
check("drawSettings renders the screen", "static void drawSettings(" in MAIN)
check("menu reaches the settings screen", "state = ST_SETTINGS" in MAIN)

# Pad-only operability: the settings input block binds every action to the pad.
start = MAIN.find("if (state == ST_SETTINGS) {")
end = MAIN.find("if (state == ST_ONLINE) {", start)
check("settings input block exists", start >= 0 and end > start)
block = MAIN[start:end] if start >= 0 and end > start else ""
for binding in (
    "GAMEPAD_BUTTON_LEFT_FACE_UP",
    "GAMEPAD_BUTTON_LEFT_FACE_DOWN",
    "GAMEPAD_BUTTON_LEFT_FACE_LEFT",
    "GAMEPAD_BUTTON_LEFT_FACE_RIGHT",
    "GAMEPAD_BUTTON_RIGHT_FACE_RIGHT",
    "padAxis(",
):
    check(f"pad binds {binding}", binding in block)

# Every keyboard binding in the block sits on a line that also offers a pad
# alternative (or feeds a variable that does).
for line in block.splitlines():
    if "IsKeyPressed" in line:
        paired = any(b in line for b in ("padPressed", "stickUp", "stickDown", "stickL", "stickR"))
        if "confirm" in line:
            paired = paired or "padPressed" in line
        check(f"keyboard paired with pad: {line.strip()[:60]}", paired)

# A / Enter / Start confirm is pad-reachable (padAnyConfirm feeds confirm).
check("confirm includes padAnyConfirm", "padAnyConfirm()" in MAIN)

# Every row is editable with Left/Right inside the block (no keyboard-only row).
# Hurling adds the hook/block assist row (additive option) and has no wind row.
for field in ("difficulty", "assists", "match_minutes", "referee_strictness", "camera_preset"):
    check(f"row edits matchSettings.{field}", f"matchSettings.{field} =" in block)
check("hurling-only hook/block row", "matchSettings.hook_block_assist =" in block)

# Values echoed on the pause screen and in the match summary; saved summaries
# carry the settings; match length is wired at match start.
check("pause screen echoes settings", "fc->paused" in MAIN and MAIN.count("gaa_match_settings_summary") >= 2)
check("match summary echoes settings", "MATCH SUMMARY" in MAIN and "gaa_match_settings_summary" in MAIN)
check("settings applied at newMatch", "game_apply_match_settings(&game, &matchSettings)" in MAIN)
check("saved match summary carries settings", "seasonState.match_settings = matchSettings" in MAIN)
check("match length wired to the clock", "periodSecs *= matchSettings.match_minutes" in MAIN)

if failures:
    print(f"FAILED (errors={len(failures)})")
    sys.exit(1)
print("Hurling settings screen contract passed.")
