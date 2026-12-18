#!/usr/bin/env python3
"""Check shared AI header rebuilds in an isolated, already-built fixture (#969).

`make -W` simulates a changed header without touching the checkout. Temporary
objects and binaries are newer than the copied sources, so this exercises an
incremental build rather than passing merely because every object is missing.
No compiler or raylib installation is required.
"""
from __future__ import annotations

import os
from pathlib import Path
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
HEADERS = ("ai_intent.h", "ai_intent_ml.h", "ai_acceptance.h")
SPORTS = {
    "Gaelic_Football_3d": ("gaelic_football", "ai_adapter.o"),
    "Hurling_3d": ("hurling_3d", "ai_bridge.o"),
}


def make(cwd: Path, *args: str) -> str:
    result = subprocess.run(["make", "--no-print-directory", *args], cwd=cwd,
                            capture_output=True, text=True)
    if result.returncode:
        raise RuntimeError(f"make {' '.join(args)} failed in {cwd}:\n{result.stderr}")
    return result.stdout


def fixture(source: Path, root: Path) -> None:
    """Copy build inputs and create dummy, up-to-date artefacts in root."""
    for sport, (binary, _) in SPORTS.items():
        dest = root / sport
        dest.mkdir(parents=True)
        shutil.copy2(source / sport / "Makefile", dest / "Makefile")
        shutil.copytree(source / sport / "src", dest / "src")
    for sub in ("gaa", "sports_core", "arena_motion", "netplay/c"):
        shutil.copytree(source / "shared" / sub, root / "shared" / sub)
    for sport, (binary, _) in SPORTS.items():
        dest = root / sport
        variables = make(dest, "-s", "--eval=__deps_fixture:; @echo $(SIM_OBJS) $(NET_OBJS) $(SIM_LIB)",
                         "__deps_fixture").split()
        if not variables or any(not path.startswith("build/") for path in variables):
            raise RuntimeError(f"unexpected build variables for {sport}: {variables}")
        # Objects must precede the archive, which must precede the binary.
        for rel in variables:
            if rel.endswith(".o"):
                path = dest / rel
                path.parent.mkdir(parents=True, exist_ok=True)
                path.touch()
        for rel in variables:
            if rel.endswith(".a"):
                (dest / rel).touch()
        (dest / binary).touch()
        if " -c " in make(dest, "-n", "sim-lib"):
            raise RuntimeError(f"{sport}: fixture unexpectedly needs a rebuild before the header change")


def audit(root: Path) -> list[str]:
    failures = []
    for sport, (binary, adapter) in SPORTS.items():
        dest = root / sport
        for header in HEADERS:
            what_if = "../shared/sports_core/" + header
            out_sim = make(dest, "-n", "-W", what_if, "sim-lib")
            out_bin = make(dest, "-n", "-W", what_if, binary)
            expected = ["build/sim/game.o", "build/sim/" + adapter]
            if header == "ai_intent.h":
                expected += ["build/sim/ai_intent.o", "build/sim/ai_intent_ml.o"]
            elif header == "ai_intent_ml.h":
                expected += ["build/sim/ai_intent_ml.o"]
            for obj in expected:
                # Archives list every object even when none was recompiled.
                if not any(" -c " in line and f"-o {obj}" in line for line in out_sim.splitlines()):
                    failures.append(f"{sport}: changing {header} did not compile {obj}")
            if not any("src/main.c" in line and f"-o {binary}" in line for line in out_bin.splitlines()):
                failures.append(f"{sport}: changing {header} did not schedule {binary}")
        if sport == "Hurling_3d":
            out = make(dest, "-n", "-W", "src/ai_bridge.h", "sim-lib")
            for obj in ("build/sim/game.o", "build/sim/ai_bridge.o"):
                if not any(" -c " in line and f"-o {obj}" in line for line in out.splitlines()):
                    failures.append(f"{sport}: changing ai_bridge.h did not compile {obj}")
    return failures


def main() -> int:
    with tempfile.TemporaryDirectory(prefix="sports-make-deps-") as tmp:
        root = Path(tmp)
        fixture(ROOT, root)
        failures = audit(root)
    for failure in failures:
        print("FAIL", failure)
    if failures:
        print(f"check_make_deps: {len(failures)} failed")
        return 1
    print("check_make_deps: incremental AI header dependency checks passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
