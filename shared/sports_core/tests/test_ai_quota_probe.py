#!/usr/bin/env python3
"""Smoke-test the #964 diagnostic, not its intentionally unfixed quota policy."""
import csv
import io
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
CORE = ROOT / "shared" / "sports_core"


def main():
    with tempfile.TemporaryDirectory() as tmp:
        binary = Path(tmp) / "probe"
        subprocess.run(shlex.split(os.environ.get("CC", "cc")) + [
            "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror", f"-I{CORE}",
            str(CORE / "tools" / "ai_quota_probe.c"), str(CORE / "ai_intent.c"),
            str(CORE / "ai_intent_ml.c"), "-lm", "-o", str(binary),
        ], check=True)
        for name in ("tactical_v1.aai", "tactical_outcome_v1.aai"):
            cmd = [str(binary), str(CORE / "models" / name)]
            first = subprocess.check_output(cmd, text=True)
            assert first == subprocess.check_output(cmd, text=True), "nondeterministic probe"
            rows = list(csv.DictReader(io.StringIO(first)))
            assert len(rows) == 12
            assert {(r["mode"], r["weights"], r["swap"]) for r in rows} == {
                (mode, weights, str(swap))
                for mode in ("rule", "learned", "hybrid")
                for weights in ("default", "strong_role") for swap in range(2)
            }
            for row in rows:
                winners = [int(row[f"x{x}"]) for x in ("-3", "-2", "-1", "1", "2", "3")]
                assert all(x in (0, 1) for x in winners)
                assert sum(winners) == int(row["contests"])
        assert subprocess.run([str(binary), str(Path(tmp) / "missing.aai")],
                              capture_output=True).returncode != 0
    print("AI quota diagnostic smoke tests passed (no gameplay quality claim)")


if __name__ == "__main__":
    main()
