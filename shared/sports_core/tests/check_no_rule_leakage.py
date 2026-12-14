#!/usr/bin/env python3
"""Requirement 6 of #695, checked as code: the presentation layer carries no rules.

Two claims, both machine-checked:

1. No shared rule leakage. The shared presentation modules (broadcast_director,
   replay_presentation, lower_third, set_piece, period_break) include nothing
   from any game - only each other and the C standard library - and reference no
   rules-engine identifiers. A game maps its own vocabulary onto the neutral
   event kinds; the shared layer never reaches back into the rules.

2. The presentation director works from shared event data. `broadcast_director`'s
   public surface takes only its own policy state, the neutral events, time and
   an allow flag - no game types - and each game's director is fed from its own
   event stream (gaelic and hurling map GameEvent onto BcEventKind; aussie rules
   hands its BroadcastDirector the MatchEvents drained from the sim).

Run from the repo root: python3 shared/sports_core/tests/check_no_rule_leakage.py
"""

from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
CORE = ROOT / "shared" / "sports_core"

PRESENTATION = [
    "broadcast_director",
    "replay_presentation",
    "lower_third",
    "set_piece",
    "period_break",
]

# The C standard library is the only outside code the shared layer may use.
LIBC = {
    "assert.h", "float.h", "math.h", "stdbool.h", "stddef.h", "stdint.h",
    "stdio.h", "stdlib.h", "string.h", "time.h",
}

# Identifiers of game rules and engines. Sport *words* are fine - a broadcast
# layer is made of them ("half-time", "penalty") - but rules *code* is not.
RULES_TOKEN = re.compile(
    r"gaa_rules|gaa_common|gaa_kernel|gaa_presentation|gaa_season|gaa_netplay"
    r"|RestartKind|MatchState|MatchEvent|AflSettings|arena_motion|netplay"
)

INCLUDE = re.compile(r'^\s*#\s*include\s+([<"])([^>"]+)[>"]', re.M)

# broadcast_director's public surface: policy state, neutral events, time, allow.
BC_TYPES = {
    "BcDirector", "BcEventKind", "BcShot", "float", "int", "unsigned",
    "void", "const char",
}
PROTO = re.compile(
    r"^((?:const\s+)?[A-Za-z_][A-Za-z0-9_]*\s*\*?)\s*([a-z_][a-z0-9_]*)\s*\(([^;]*)\)\s*;",
    re.M,
)

failures: list[str] = []


def fail(msg: str) -> None:
    failures.append(msg)
    print(f"  FAIL  {msg}")


def check_shared_modules() -> None:
    print("shared presentation modules carry no game rules:")
    for name in PRESENTATION:
        for suffix in (".h", ".c"):
            path = CORE / f"{name}{suffix}"
            text = path.read_text(encoding="utf-8", errors="replace")
            problems = 0
            for kind, target in INCLUDE.findall(text):
                if kind == '"':
                    resolved = (path.parent / target).resolve()
                    if not resolved.is_file() or CORE not in resolved.parents:
                        fail(f"{name}{suffix}: includes {target!r} outside shared/sports_core")
                        problems += 1
                else:
                    if target not in LIBC:
                        fail(f"{name}{suffix}: includes <{target}> outside the C standard library")
                        problems += 1
            m = RULES_TOKEN.search(text)
            if m:
                fail(f"{name}{suffix}: references rules identifier {m.group(0)!r}")
                problems += 1
            if not problems:
                print(f"  ok    {name}{suffix}")


def check_director_surface() -> None:
    print("the director's public surface is shared event data:")
    header = (CORE / "broadcast_director.h").read_text(encoding="utf-8", errors="replace")
    body = re.sub(r"/\*.*?\*/", "", header, flags=re.S)  # the prose may name sports
    seen = 0
    for ret, name, params in PROTO.findall(body):
        seen += 1
        ret_type = " ".join(ret.split())
        if ret_type.rstrip(" *") not in BC_TYPES and ret_type not in BC_TYPES:
            fail(f"broadcast_director.h: {name} returns {ret_type!r}, not shared event data")
        for param in params.split(","):
            p = " ".join(param.split())
            if not p or p == "void":
                continue
            p_type = " ".join(p.split()[:-1])  # drop the parameter name
            if p_type.rstrip(" *") not in BC_TYPES and p_type not in BC_TYPES:
                fail(f"broadcast_director.h: {name} takes {p_type!r} ({p!r}), not shared event data")
    if seen < 5:
        fail(f"broadcast_director.h: parsed only {seen} prototypes - the parser is wrong")
    else:
        print(f"  ok    {seen} prototypes, every parameter and return is Bc* or a primitive")


def check_rules_physics_pure() -> None:
    print("difficulty scales the CPU only - rules and physics never see it:")
    token = re.compile(r"cpu_tune|GaaDifficultyTuning|gaa_difficulty_tuning|gaa_match_settings")
    clean = True
    for rel in (
        "shared/gaa/gaa_kernel.c", "shared/gaa/gaa_kernel.h",
        "shared/gaa/gaa_rules.h", "shared/gaa/gaa_common.c", "shared/gaa/gaa_common.h",
        "shared/sports_core/ball_physics.c", "shared/sports_core/contest_impulse.c",
    ):
        text = (ROOT / rel).read_text(encoding="utf-8", errors="replace")
        m = token.search(text)
        if m:
            fail(f"{rel}: references difficulty identifier {m.group(0)!r}")
            clean = False
    if clean:
        print("  ok    no rules or physics source references the difficulty tuning")


def check_consumers() -> None:
    print("each game's director is fed from its own event stream:")
    for game, rel in (
        ("gaelic", "Gaelic_Football_3d/src/main.c"),
        ("hurling", "Hurling_3d/src/main.c"),
    ):
        text = (ROOT / rel).read_text(encoding="utf-8", errors="replace")
        if "bc_director_update(" not in text:
            fail(f"{rel}: does not offer events to the shared director")
        elif "return BC_EVENT_" not in text:
            fail(f"{rel}: no mapping from its own vocabulary onto BcEventKind")
        else:
            print(f"  ok    {game}: maps its own events and drives bc_director_update")

    ts_dir = ROOT / "aussies_rules_3d" / "src"
    director = (ts_dir / "render" / "broadcastDirector.ts").read_text(encoding="utf-8", errors="replace")
    main = (ts_dir / "main.ts").read_text(encoding="utf-8", errors="replace")
    bad_imports = [
        spec for spec in re.findall(r"from\s+'([^']+)'", director)
        if "/sim/" in spec or "engine" in spec
    ]
    if bad_imports:
        fail(f"broadcastDirector.ts imports the simulation: {bad_imports}")
    elif not re.search(r"broadcastDirector\.update\(\s*dt,\s*stepEvents", main):
        fail("main.ts does not hand the director the drained event stream (stepEvents)")
    else:
        print("  ok    aussie: imports no engine and is handed the MatchEvent stream")


def main() -> int:
    check_shared_modules()
    check_director_surface()
    check_rules_physics_pure()
    check_consumers()
    if failures:
        print(f"\n{len(failures)} rule-leakage failure(s).")
        return 1
    print("\nNo rule leakage: the presentation layer works from shared event data.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
