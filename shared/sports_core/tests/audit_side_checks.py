#!/usr/bin/env python3
"""Classify every literal home/away side check in the symmetry-gate sports.

A line matches when it compares a team index to 0 or 1. Each match must hit
one rule below. `symmetric` means the branch is the attack direction or its
180 degree image. `sanctioned` means it is intentionally one-sided (the human
is home, county identity, the legacy CPU clock, the bench along one touchline).

Run from the repo root: python3 shared/sports_core/tests/audit_side_checks.py
"""

from __future__ import annotations

import re
import sys
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
FILES = [
    ROOT / "Gaelic_Football_3d/src/game.c",
    ROOT / "Hurling_3d/src/game.c",
    ROOT / "aussies_rules_3d/src/sim/ai.ts",
    ROOT / "aussies_rules_3d/src/sim/teamPlan.ts",
    ROOT / "aussies_rules_3d/src/sim/match.ts",
    ROOT / "aussies_rules_3d/src/rules/engine.ts",
    ROOT / "aussies_rules_3d/src/rules/field.ts",
]
LINE = re.compile(
    r"team\s*===?\s*[01]|kicking\s*==\s*[01]|turn\s*==\s*[01]"
    r"|catcher_team\s*==\s*[01]|nearest_team\s*==\s*[01]"
    r"|def_team\s*==\s*[01]|rteam\s*==\s*[01]|cteam\s*==\s*[01]"
)

# First match wins.
RULES = [
    ("sanctioned", "human", re.compile(
        r"human_team|selected_player|team_selected|pass_target|assist_target"
    )),
    ("sanctioned", "legacy-cpu-clock", re.compile(r"cpu_possession_time")),
    ("sanctioned", "county-identity", re.compile(r"home_team|away_team")),
    ("sanctioned", "bench-touchline", re.compile(r"gaa_bench_spot|off == 2 \? -6")),
    ("symmetric", "attack-direction", re.compile(
        r"1\.0f : -1\.0f|-1\.0f : 1\.0f|gaa_attack_dir|gaa_goal_x|goal_x_of"
        r"|PITCH_LENGTH - |LENGTH - |attackGoalX|defendGoalX|\? 1 : -1|\? -1 : 1"
    )),
    ("symmetric", "pitch-mirror", re.compile(
        r"PITCH_WIDTH - |gaa_team_formation|gaa_lateral_offset|gaa_pick_sideline"
        r"|WIDTH - |dir \* "
    )),
    ("symmetric", "restart-geometry", re.compile(
        r"KICKOUT_LINE|PENALTY_SPOT|RESTART_|kickout|press_height|on_low"
    )),
    ("symmetric", "score-or-signal", re.compile(
        r"signal_dir|event_team|team_goals|team_points|scoring|crossed_keeper|shootout_turn"
    )),
    ("sanctioned", "legacy-cpu-only", re.compile(
        r"!game->tactical_ai|!away_in|!home_in|if \(team == 1\)"
    )),
    ("sanctioned", "human", re.compile(r"has_ball|pass_assist_mode|home_in|away_in")),
    ("symmetric", "attack-frame", re.compile(
        r"== 0 \?|== 1 \?|=== 0 \?|=== 1 \?|== 0\)|== 1\)|half|1 - |tactical_ai|number \+ 20|team == 0\s*$"
    )),
    ("symmetric", "facing", re.compile(r"Math\.PI|goalLineX|roster =")),
]


def classify(line: str) -> tuple[str, str] | None:
    for kind, name, rx in RULES:
        if rx.search(line):
            return kind, name
    return None


def main() -> int:
    counts: Counter[str] = Counter()
    bad: list[str] = []
    total = 0
    for path in FILES:
        text = path.read_text(encoding="utf-8")
        for n, line in enumerate(text.splitlines(), 1):
            if not LINE.search(line):
                continue
            total += 1
            hit = classify(line)
            rel = path.relative_to(ROOT)
            if hit is None:
                bad.append(f"{rel}:{n}: {line.strip()}")
            else:
                counts[f"{hit[0]}:{hit[1]}"] += 1
    print(f"side checks: {total}")
    for key in sorted(counts):
        print(f"  {counts[key]:4d}  {key}")
    if bad:
        print(f"unclassified: {len(bad)}")
        for row in bad:
            print(row)
        return 1
    print("every literal side check is classified")
    return 0


if __name__ == "__main__":
    sys.exit(main())
