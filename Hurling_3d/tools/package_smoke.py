#!/usr/bin/env python3
"""Verify an extracted desktop package without consulting the source tree."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys


REQUIRED_ASSETS = (
    "assets/hurler_home.glb", "assets/hurler_away.glb",
    "assets/hurler_squad.glb", "assets/hurler_squad.parts",
    "assets/sliotar.glb", "assets/hurler_squad.motion.json",
    "assets/hurler_home.motion.json", "assets/hurler_away.motion.json",
    "assets/clips.json", "assets/BarlowSemiCondensed-Bold.ttf",
    "assets/OFL-Barlow.txt", "assets/input/gamecontrollerdb.txt",
    "assets/textures/kit_home.png", "assets/textures/kit_away.png",
    "assets/textures/kit_gk_home.png", "assets/textures/kit_gk_away.png",
    "assets/textures/kit_referee.png", "assets/textures/kit_umpire.png",
    "assets/textures/kit_normal.png", "assets/textures/kit_rough_ao.png",
    "assets/textures/turf_normal.png",
)


def digest(path):
    value = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            value.update(block)
    return value.hexdigest()


def verify_files(root):
    manifest = json.loads((root / "release-manifest.json").read_text(encoding="utf-8"))
    checksums = {}
    for line in (root / "SHA256SUMS").read_text(encoding="ascii").splitlines():
        expected, relative = line.split("  ", 1)
        path = (root / relative).resolve()
        if root.resolve() not in path.parents:
            raise ValueError(f"checksum path escapes package: {relative}")
        if relative in checksums:
            raise ValueError(f"duplicate checksum entry: {relative}")
        if not path.is_file() or digest(path) != expected:
            raise ValueError(f"missing or incorrect SHA-256: {relative}")
        checksums[relative] = expected

    actual = {
        path.relative_to(root).as_posix()
        for path in root.rglob("*")
        if path.is_file() and path.name != "SHA256SUMS"
    }
    if actual != set(checksums):
        raise ValueError(
            f"checksum inventory mismatch; unlisted={sorted(actual - set(checksums))}, "
            f"missing={sorted(set(checksums) - actual)}"
        )
    absent = [name for name in REQUIRED_ASSETS if not (root / name).is_file()]
    if absent:
        raise ValueError(f"required runtime assets missing: {', '.join(absent)}")
    if manifest.get("rules_or_gameplay_modified") is not False:
        raise ValueError("manifest must confirm that rules/gameplay were not modified")
    executable = root / manifest["binary"]
    if not executable.is_file():
        raise ValueError(f"manifest executable is absent: {manifest['binary']}")
    if not manifest.get("source_commit") or manifest["source_commit"] == "unknown":
        raise ValueError("release manifest has no source commit")
    print(
        f"PASS package inventory: {len(actual)} files, "
        f"{sum((root / name).stat().st_size for name in REQUIRED_ASSETS)} bytes of required assets"
    )
    return executable, manifest


def run_headless(executable, root):
    env = os.environ.copy()
    library_dir = root / "lib"
    if library_dir.is_dir():
        existing = env.get("LD_LIBRARY_PATH")
        env["LD_LIBRARY_PATH"] = (
            str(library_dir) if not existing else f"{library_dir}{os.pathsep}{existing}"
        )
    result = subprocess.run(
        [str(executable), "--sim-hash", "180"],
        cwd=root,
        env=env,
        capture_output=True,
        text=True,
        timeout=30,
    )
    combined = result.stdout + result.stderr
    if result.returncode or "schedule=sim-hash" not in combined or "game_state_hash" not in combined:
        raise RuntimeError(
            f"packaged --sim-hash failed with exit {result.returncode}:\n{combined[-4000:]}"
        )
    print("PASS packaged executable: --sim-hash 180")


def run_graphics(executable, root):
    result = subprocess.run(
        [str(executable), "--bench", "120", "--bench-report", "--cpu-skin"],
        cwd=root,
        capture_output=True,
        text=True,
        timeout=180,
    )
    combined = result.stdout + result.stderr
    if result.returncode or "BENCH_REPORT" not in combined:
        raise RuntimeError(
            f"display smoke failed with exit {result.returncode}:\n{combined[-4000:]}"
        )
    if "could not load assets/" in combined or ("clip '" in combined and " missing" in combined):
        raise RuntimeError(f"display smoke reported a missing runtime asset:\n{combined[-4000:]}")
    print("PASS graphics startup: 120-frame bench and asset-load log")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--graphics", action="store_true", help="run a display-dependent 120-frame bench")
    args = parser.parse_args()
    root = Path(__file__).resolve().parent
    try:
        executable, _ = verify_files(root)
        run_headless(executable, root)
        if args.graphics:
            run_graphics(executable, root)
    except (OSError, ValueError, KeyError, RuntimeError, subprocess.TimeoutExpired) as error:
        print(f"FAIL package smoke: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
