#!/usr/bin/env python3
"""Audit cross-folder sibling dependencies inside sprite_forge/ (#413, #414).

Fails closed on any new sibling-repo path reference in sprite_forge/sforge/ or
sprite_forge/tools/ outside the documented legacy/optional allowlist.
"""
from __future__ import annotations

import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

SF_ROOT = Path(__file__).resolve().parents[1]
PAT = re.compile(r"(?:\.\./|['\"])(?:Gaelic_Football_3d|Hurling_3d|aussies_rules_3d|HD_Fighter|arena-fc)\b")

# Existing documented optional/CLI glue pending explicit game-side relocation.
ALLOWLIST = {
    "sforge/gaelic_clip.py",
    "sforge/gaelic_fit.py",
    "sforge/hdfighter.py",
    "sforge/helptext.py",
    "sforge/meshy_cli.py",
    "sforge/sport_profiles.py",
    "tools/blender_gaelic.py",
    "tools/blender_hd.py",
    "tools/compare_hd.py",
    "tools/gaelic_forge.py",
    "tools/gaelic_squad.py",
    "tools/hd_install.py",
    "tools/mh_verify_blender.py",
    "tools/retag_motions.py",
    "tools/runpod_soccertrack.sh",
    "tools/squad.py",
    "tools/test_gaelic_clip_merge.py",
    "tools/test_gaelic_fit.py",
    "tools/test_gamemesh.py",
    "tools/test_hd_v10.py",
    "tools/test_look.py",
    "tools/test_lookbuild.py",
    "tools/test_meshy.py",
    "tools/test_motion_sidecar.py",
    "tools/test_photogrammetry.py",
    "tools/test_pitchside.py",
    "tools/test_skinlod.py",
    "tools/test_skinshade.py",
    "tools/test_sport_profiles.py",
    "tools/test_tailor.py",
    "tools/train_learned_match.py",
    "tools/train_tactical_ai.py",
    "tools/train_lifter.py",
    # #829 sport fit profiles + their verifier tests (declare per-sport template/qasockets)
    "sforge/sport_profiles.py",
    "tools/test_motion_sidecar.py",
    "tools/test_sport_profiles.py",
}


def scan_cross_folder_refs() -> tuple[list[str], list[str]]:
    allowed_hits: list[str] = []
    unexpected_hits: list[str] = []
    for sub in ("sforge", "tools"):
        for path in sorted((SF_ROOT / sub).rglob("*")):
            if not path.is_file() or path.suffix not in (".py", ".sh"):
                continue
            rel = path.relative_to(SF_ROOT).as_posix()
            if rel == "tools/check_self_contained.py":
                continue
            text = path.read_text(encoding="utf-8", errors="replace")
            for lineno, line in enumerate(text.splitlines(), 1):
                if PAT.search(line):
                    hit = f"{rel}:{lineno}: {line.strip()}"
                    if rel in ALLOWLIST:
                        allowed_hits.append(hit)
                    else:
                        unexpected_hits.append(hit)
    return allowed_hits, unexpected_hits


def verify_isolated_copy() -> None:
    """Prove a split-out copy of sprite_forge/ passes schema and self-check without siblings."""
    with tempfile.TemporaryDirectory(prefix="sf_isolated_") as tmp:
        dest = Path(tmp) / "sprite_forge"
        for sub in ("schemas", "game_packs", "motion_library", "tools", "CONTRACT.md"):
            src = SF_ROOT / sub
            if src.is_dir():
                shutil.copytree(src, dest / sub)
            elif src.is_file():
                shutil.copy2(src, dest / sub)
        res = subprocess.run(
            [sys.executable, str(dest / "tools" / "validate_schemas.py")],
            cwd=str(dest),
            capture_output=True,
            text=True,
        )
        if res.returncode != 0:
            raise RuntimeError(f"Isolated validate_schemas failed:\n{res.stdout}\n{res.stderr}")


def main() -> int:
    allowed, unexpected = scan_cross_folder_refs()
    if unexpected:
        print("ERROR: unexpected cross-folder dependency outside allowlist:", file=sys.stderr)
        for u in unexpected:
            print(" ", u, file=sys.stderr)
        return 1
    verify_isolated_copy()
    print(f"Self-containment check passed ({len(allowed)} legacy allowlisted hits, 0 unexpected, isolated copy OK).")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
