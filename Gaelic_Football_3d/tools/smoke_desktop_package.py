#!/usr/bin/env python3
"""Validate packaged runtime files and run a seeded headless simulation."""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import subprocess
import sys
from pathlib import Path


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parent)
    parser.add_argument("--platform", choices=("windows-x64", "linux-x64"), required=True)
    args = parser.parse_args()
    root = args.root.resolve()
    manifest_path = root / "release-manifest.json"
    if not manifest_path.is_file():
        parser.error(f"release manifest not found: {manifest_path}")
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    if manifest.get("platform") != args.platform or manifest.get("architecture") != "x86_64":
        parser.error("manifest platform/architecture does not match the requested smoke target")

    for record in manifest.get("files", []):
        path = root / Path(record["path"])
        if not path.is_file():
            raise SystemExit(f"missing package file: {record['path']}")
        if path.stat().st_size != record["size_bytes"] or sha256(path) != record["sha256"]:
            raise SystemExit(f"package file does not match manifest: {record['path']}")

    required = (
        "assets/models/gaelic_player.glb",
        "assets/models/gaelic_ball.glb",
        "assets/input/gamecontrollerdb.txt",
        "assets/BarlowSemiCondensed-Bold.ttf",
        "assets/OFL-Barlow.txt",
        "assets/textures/kit_home.png",
    )
    for relative in required:
        if not (root / relative).is_file():
            raise SystemExit(f"missing required runtime resource: {relative}")

    executable = root / ("gaelic_football.exe" if args.platform == "windows-x64" else "gaelic_football")
    env = os.environ.copy()
    if args.platform == "linux-x64":
        bundled_libs = root / "lib"
        env["LD_LIBRARY_PATH"] = str(bundled_libs) + (
            os.pathsep + env["LD_LIBRARY_PATH"] if env.get("LD_LIBRARY_PATH") else ""
        )
    asset_result = subprocess.run(
        [str(executable), "--asset-smoke"],
        cwd=Path.home(),
        env=env,
        check=False,
        capture_output=True,
        text=True,
        timeout=120,
    )
    if asset_result.returncode or "PACKAGED_ASSETS_OK count=19" not in asset_result.stdout:
        raise SystemExit(
            f"packaged asset smoke failed ({asset_result.returncode}):\n"
            f"{asset_result.stdout}\n{asset_result.stderr}"
        )
    result = subprocess.run(
        [str(executable), "--sim-hash", "60"],
        cwd=Path.home(),
        env=env,
        check=False,
        capture_output=True,
        text=True,
        timeout=120,
    )
    if result.returncode:
        raise SystemExit(
            f"packaged simulation smoke failed ({result.returncode}):\n{result.stdout}\n{result.stderr}"
        )
    if "game_state_hash gaelic schedule=sim-hash tick=60 hash=" not in result.stdout:
        raise SystemExit(f"packaged binary did not complete 60 ticks:\n{result.stdout}\n{result.stderr}")
    print(
        f"PACKAGED_SMOKE_OK platform={args.platform} "
        f"files={len(manifest['files'])} assets=19 ticks=60"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
