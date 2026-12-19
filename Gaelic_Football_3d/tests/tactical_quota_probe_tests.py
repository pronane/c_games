#!/usr/bin/env python3
"""Smoke-test the opt-in counterfactual observer; do not pin current bias."""
import csv
import io
from pathlib import Path
import subprocess

SPORT = Path(__file__).resolve().parents[1]
MODEL = SPORT.parent / "shared/sports_core/models/tactical_outcome_v1.aai"
OBSERVER = SPORT / "build/tactical_quota_probe"
REFERENCE = SPORT / "build/tactical_quota_probe_ref"
MATCH_FIELDS = ("seed", "home_score", "away_score", "free_awards",
                "home_possession", "away_possession", "rolling_state_hash")


def run(binary, mode):
    output = subprocess.check_output([str(binary), mode, str(MODEL), "1", "10800"], text=True)
    rows = list(csv.DictReader(io.StringIO(output)))
    assert len(rows) == 1
    return rows[0]


def same_match(observed, reference):
    return all(observed[k] == reference[k] for k in MATCH_FIELDS)


def main():
    for mode in ("rule", "learned", "hybrid"):
        observed, reference = run(OBSERVER, mode), run(REFERENCE, mode)
        assert same_match(observed, reference), (mode, observed, reference)
        altered = dict(reference, rolling_state_hash="deliberately-different")
        assert not same_match(observed, altered), "rolling hash mismatch was not detected"
        assert int(observed["calls"]) > 0 and int(reference["calls"]) == 0
        for team in ("home", "away"):
            assert int(observed[f"raw_{team}"]) - int(observed[f"final_{team}"]) == int(observed[f"demoted_{team}"])
        assert int(observed["swapped_changed"]) <= int(observed["over_quota"])
        assert int(observed["final_over_quota"]) <= int(observed["over_quota"])
    # Nondegenerate fixture: the observer actually encounters quota processing.
    assert int(run(OBSERVER, "learned")["over_quota"]) > 0
    assert subprocess.run([str(OBSERVER), "unknown", str(MODEL), "1", "10"], capture_output=True).returncode != 0
    assert subprocess.run([str(OBSERVER), "learned", "missing.aai", "1", "10"], capture_output=True).returncode != 0
    for invalid in ("0", "1junk", "999999999999999999999999999"):
        assert subprocess.run([str(OBSERVER), "rule", str(MODEL), invalid, "10"], capture_output=True).returncode != 0
    print("Tactical quota observer tests passed (match and rolling hash parity; not a quality gate)")


if __name__ == "__main__":
    main()
