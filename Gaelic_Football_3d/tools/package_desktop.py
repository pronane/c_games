#!/usr/bin/env python3
"""Stage and archive a native Gaelic Football 3D desktop release."""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import platform
import re
import shutil
import struct
import subprocess
import sys
import tarfile
import zipfile
from datetime import datetime, timezone
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
RUNTIME_ASSETS = (
    "assets/BarlowSemiCondensed-Bold.ttf",
    "assets/OFL-Barlow.txt",
    "assets/input/gamecontrollerdb.txt",
    "assets/models/gaelic_ball.glb",
    "assets/models/gaelic_player.glb",
    "assets/models/gaelic_player.motion.json",
    "assets/models/gaelic_player.parts",
    "assets/models/meshy_clips.json",
    "assets/models/MODEL_PROVENANCE.md",
    "assets/textures/ball_normal.png",
    "assets/textures/ball_rough_ao.png",
    "assets/textures/kit_away.png",
    "assets/textures/kit_gk_away.png",
    "assets/textures/kit_gk_home.png",
    "assets/textures/kit_home.png",
    "assets/textures/kit_normal.png",
    "assets/textures/kit_referee.png",
    "assets/textures/kit_rough_ao.png",
    "assets/textures/kit_umpire.png",
    "assets/textures/turf_normal.png",
)
WINDOWS_DLLS = ("glfw3.dll", "libraylib.dll", "libwinpthread-1.dll")
SYSTEM_LINUX_LIBRARIES = {
    "libc", "libm", "libpthread", "libdl", "librt", "ld-linux",
}


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def file_inventory(root: Path) -> tuple[list[dict[str, object]], int]:
    records = []
    total = 0
    for path in sorted(p for p in root.rglob("*") if p.is_file() and p.name != "release-manifest.json"):
        size = path.stat().st_size
        total += size
        records.append({
            "path": path.relative_to(root).as_posix(),
            "size_bytes": size,
            "sha256": sha256(path),
        })
    return records, total


def binary_architecture(path: Path, target: str) -> None:
    data = path.read_bytes()[:4096]
    if target == "windows-x64":
        if len(data) < 64 or data[:2] != b"MZ":
            raise RuntimeError(f"{path} is not a Windows PE executable")
        pe_offset = struct.unpack_from("<I", data, 0x3C)[0]
        with path.open("rb") as stream:
            stream.seek(pe_offset)
            header = stream.read(6)
        if len(header) < 6 or header[:4] != b"PE\0\0" or struct.unpack_from("<H", header, 4)[0] != 0x8664:
            raise RuntimeError(f"{path} is not a Windows x64 executable")
    else:
        if len(data) < 20 or data[:4] != b"\x7fELF" or data[4] != 2 or struct.unpack_from("<H", data, 18)[0] != 62:
            raise RuntimeError(f"{path} is not a Linux x64 ELF executable")


def copy_required_assets(stage: Path) -> None:
    for relative in RUNTIME_ASSETS:
        source = ROOT / relative
        if not source.is_file():
            raise RuntimeError(f"required runtime asset is missing: {relative}")
        target = stage / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(source, target)


def windows_runtime_dir(arg: str | None) -> Path:
    if arg:
        base = Path(arg)
    else:
        root = os.environ.get("MSYS2_ROOT", r"C:\msys64")
        base = Path(root) / "ucrt64"
    bin_dir = base / "bin"
    missing = [name for name in WINDOWS_DLLS if not (bin_dir / name).is_file()]
    if missing:
        raise RuntimeError(
            "missing required MSYS2 UCRT64 runtime DLL(s) in "
            f"{bin_dir}: {', '.join(missing)}"
        )
    return bin_dir


def linux_runtime_libraries(binary: Path) -> list[Path]:
    if not shutil.which("ldd"):
        raise RuntimeError("ldd is required to inspect and package Linux runtime libraries")
    result = subprocess.run(
        ["ldd", str(binary)], check=False, capture_output=True, text=True
    )
    if result.returncode:
        raise RuntimeError(f"ldd failed for {binary}:\n{result.stdout}{result.stderr}")
    if "not found" in result.stdout:
        raise RuntimeError(f"unresolved Linux runtime dependency:\n{result.stdout}")
    selected = []
    for line in result.stdout.splitlines():
        match = re.search(r"=>\s+(/[^\s]+)", line)
        if not match:
            match = re.match(r"\s*(/[^\s]+)", line)
        if not match:
            continue
        library = Path(match.group(1))
        name = library.name
        if name.startswith(("libraylib.so", "libglfw.so", "libglfw3.so")):
            selected.append(library.resolve())
    return sorted(set(selected))


def git_metadata() -> dict[str, object]:
    def git(*args: str) -> str:
        try:
            return subprocess.run(
                ["git", "-C", str(ROOT), *args],
                check=True, capture_output=True, text=True,
            ).stdout.strip()
        except (OSError, subprocess.CalledProcessError):
            return "unknown"

    return {
        "commit": git("rev-parse", "HEAD"),
    }


def run_smoke(stage: Path, target: str) -> None:
    command = [
        sys.executable,
        str(stage / "smoke_desktop_package.py"),
        "--root",
        str(stage),
        "--platform",
        target,
    ]
    subprocess.run(command, cwd=Path.home(), check=True)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--platform", required=True, choices=("windows-x64", "linux-x64"))
    parser.add_argument("--binary", required=True, type=Path)
    parser.add_argument("--out", type=Path, default=ROOT / "dist")
    parser.add_argument("--raylib-dir", help="MSYS2 UCRT64 prefix or Linux raylib prefix")
    parser.add_argument("--smoke", action="store_true", help="run the packaged headless simulation smoke check")
    args = parser.parse_args()

    binary = args.binary.resolve()
    if not binary.is_file():
        parser.error(f"binary does not exist: {binary}")
    binary_architecture(binary, args.platform)

    out = args.out.resolve()
    package_name = f"gaelic-football-3d-{args.platform}"
    stage = out / package_name
    archive = out / (package_name + (".zip" if args.platform == "windows-x64" else ".tar.gz"))
    out.mkdir(parents=True, exist_ok=True)
    if stage.exists():
        shutil.rmtree(stage)
    stage.mkdir(parents=True)

    executable_name = "gaelic_football.exe" if args.platform == "windows-x64" else "gaelic_football"
    shutil.copy2(binary, stage / executable_name)
    copy_required_assets(stage)
    for filename in ("README.md", "DESKTOP_RELEASE.md"):
        shutil.copy2(ROOT / filename, stage / filename)
    for filename in ("run_release.bat", "run_release.sh", "smoke_desktop_package.py"):
        shutil.copy2(ROOT / "tools" / filename, stage / filename)

    runtime_libraries = []
    if args.platform == "windows-x64":
        runtime_dir = windows_runtime_dir(args.raylib_dir)
        for name in WINDOWS_DLLS:
            shutil.copy2(runtime_dir / name, stage / name)
        runtime_libraries = list(WINDOWS_DLLS)
    else:
        lib_dir = stage / "lib"
        for library in linux_runtime_libraries(binary):
            lib_dir.mkdir(exist_ok=True)
            destination = lib_dir / library.name
            shutil.copy2(library, destination)
            runtime_libraries.append(destination.relative_to(stage).as_posix())

    version_match = re.search(r"^# .+v([0-9][^\s]*)", (ROOT / "README.md").read_text(encoding="utf-8"), re.MULTILINE)
    version = version_match.group(1) if version_match else "unknown"
    metadata = {
        "game": "Sunday League: Gaelic Football 3D",
        "version": version,
        "platform": args.platform,
        "architecture": "x86_64",
        "built_at_utc": datetime.now(timezone.utc).isoformat(),
        "toolchain": {
            "compiler": os.environ.get("CC", "gcc"),
            "host": platform.platform(),
            "raylib_prefix": args.raylib_dir or os.environ.get("RAYLIB_DIR", "system"),
        },
        "source": git_metadata(),
        "runtime_libraries_bundled": runtime_libraries,
    }
    (stage / "build-metadata.json").write_text(
        json.dumps(metadata, indent=2, sort_keys=True) + "\n", encoding="utf-8"
    )
    records, installed_bytes = file_inventory(stage)
    internal_manifest = {
        "schema_version": 1,
        **metadata,
        "installed_bytes": installed_bytes,
        "files": records,
        "external_runtime_dependencies": (
            ["Windows system libraries and UCRT runtime"]
            if args.platform == "windows-x64"
            else ["glibc", "X11", "OpenGL/Mesa and desktop audio/display services"]
        ),
    }
    (stage / "release-manifest.json").write_text(
        json.dumps(internal_manifest, indent=2, sort_keys=True) + "\n", encoding="utf-8"
    )

    if archive.exists():
        archive.unlink()
    if args.platform == "windows-x64":
        with zipfile.ZipFile(archive, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as output:
            for path in sorted(p for p in stage.rglob("*") if p.is_file()):
                output.write(path, (Path(package_name) / path.relative_to(stage)).as_posix())
    else:
        with tarfile.open(archive, "w:gz", compresslevel=9) as output:
            output.add(stage, arcname=package_name)

    archive_size = archive.stat().st_size
    external_manifest = {
        **internal_manifest,
        "archive": {
            "filename": archive.name,
            "size_bytes": archive_size,
            "sha256": sha256(archive),
        },
    }
    manifest_path = archive.with_suffix(archive.suffix + ".manifest.json")
    manifest_path.write_text(json.dumps(external_manifest, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    archive.with_suffix(archive.suffix + ".sha256").write_text(
        f"{external_manifest['archive']['sha256']}  {archive.name}\n", encoding="ascii"
    )
    if args.smoke:
        run_smoke(stage, args.platform)
    print(f"Package: {archive}")
    print(f"Installed bytes: {installed_bytes}")
    print(f"Compressed bytes: {archive_size}")
    print(f"SHA-256: {external_manifest['archive']['sha256']}")
    print(f"Manifest: {manifest_path}")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (OSError, RuntimeError, subprocess.CalledProcessError) as error:
        print(f"package_desktop: {error}", file=sys.stderr)
        raise SystemExit(1)
