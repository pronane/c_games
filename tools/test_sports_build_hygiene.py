#!/usr/bin/env python3
"""Guard the generated files accidentally committed in #986 (#990)."""
import shutil
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OUTPUTS = {
    "Gaelic_Football_3d": (
        "ai_intent_ml_ab_O0", "ai_match_ab", "ai_outcome_collect", "aiml_o0.txt",
        "aiml_o2.txt", "learned_match_ab", "learned_match_ab_report.json",
    ),
    "Hurling_3d": (
        "ai_match_ab", "ai_outcome_collect", "ai_sim_tests", "broadcast_director_tests",
        "core_tests", "difficulty_tests", "fixed_step_tests", "frame_governor_tests",
        "gaa_tests", "governor_sim_guard_tests", "grip_contact_tests", "human_control_tests",
        "lower_third_tests", "matcher_sim_tests", "motion_sidecar_tests", "pad_common_tests",
        "period_break_tests", "presentation_cost", "replay_presentation_tests", "set_piece_tests",
    ),
}


def run(*args, cwd):
    return subprocess.run(args, cwd=cwd, check=True, text=True, capture_output=True)


def main():
    outputs = {
        game: tuple(name for original in names
                    for name in ((original, original + '.exe')
                                 if '.' not in original else (original,)))
        for game, names in OUTPUTS.items()
    }
    paths = [f"{game}/{name}" for game, names in outputs.items() for name in names]
    # REST checkout fallback has no Git metadata. Still test the ignore and
    # clean contracts there; check the index whenever a real checkout exists.
    if (ROOT / ".git").exists():
        tracked = run("git", "ls-files", "--", *paths, cwd=ROOT).stdout.splitlines()
        assert not tracked, f"generated outputs are tracked: {tracked}"
    else:
        print("No Git metadata; index check skipped")
    with tempfile.TemporaryDirectory(prefix="sports-build-hygiene-") as tmp:
        root = Path(tmp)
        run("git", "init", "-q", cwd=root)
        for game, names in outputs.items():
            target = root / game
            target.mkdir()
            for name in (".gitignore", "Makefile"):
                shutil.copyfile(ROOT / game / name, target / name)
            for name in names:
                (target / name).touch()
        ignored = run("git", "check-ignore", "--no-index", "--", *paths, cwd=root)
        assert set(ignored.stdout.splitlines()) == set(paths), "not all outputs are ignored"
        for game in OUTPUTS:
            run("make", "-C", str(root / game), "clean", cwd=root)
        remaining = [p for p in paths if (root / p).exists()]
        assert not remaining, f"clean left generated outputs: {remaining}"
    print("Sports build hygiene: tracked, ignore, and clean checks passed")


if __name__ == "__main__":
    main()
