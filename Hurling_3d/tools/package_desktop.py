#!/usr/bin/env python3
"""Build a self-contained, game-specific Hurling 3D desktop package."""

from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import shutil
import subprocess
import sys
import tarfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]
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
WINDOWS_SYSTEM_DLLS = {
    "advapi32.dll", "bcrypt.dll", "cfgmgr32.dll", "comdlg32.dll", "gdi32.dll",
    "kernel32.dll", "ntdll.dll", "ole32.dll", "oleaut32.dll", "opengl32.dll",
    "setupapi.dll", "shell32.dll", "ucrtbase.dll", "user32.dll", "uuid.dll",
    "version.dll", "winhttp.dll", "winmm.dll", "ws2_32.dll",
}
LINUX_SYSTEM_LIBS = {
    "libc.so.6", "libm.so.6", "libpthread.so.0", "libdl.so.2", "librt.so.1",
    "ld-linux-x86-64.so.2", "linux-vdso.so.1",
}
LINUX_GRAPHICS_PREFIXES = (
    "libGL", "libEGL", "libGLES", "libX", "libxcb", "libwayland",
    "libdrm", "libgbm", "libudev", "libsystemd", "libxkb",
)


def runtime_asset_files(assets_dir: Path) -> list[Path]:
    """Keep authored/runtime content; omit generated animation preview sheets."""
    return sorted(
        p for p in assets_dir.rglob("*")
        if p.is_file() and not (
            p.parent == assets_dir and p.name.startswith("clip_") and p.suffix == ".png"
        )
    )


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def capture(command: list[str], cwd: Path | None = None) -> str:
    result = subprocess.run(command, cwd=cwd, check=True, text=True, capture_output=True)
    return result.stdout + result.stderr


def git_value(*args: str) -> str:
    try:
        return capture(["git", "-C", str(ROOT), *args]).strip()
    except (OSError, subprocess.CalledProcessError):
        return "unknown"


def pe_imports(path: Path, objdump: str) -> list[str]:
    return re.findall(r"^\s*DLL Name:\s*(\S+)", capture([objdump, "-p", str(path)]), re.M)


def copy_windows_runtime(stage: Path, executable: Path, dll_dirs: list[Path],
                         objdump: str) -> list[str]:
    pending = pe_imports(executable, objdump)
    copied: dict[str, Path] = {}
    windows = Path(os.environ.get("SystemRoot", r"C:\Windows"))
    candidates = {
        p.name.lower(): p
        for directory in dll_dirs if directory.is_dir()
        for p in directory.iterdir() if p.is_file()
    }
    while pending:
        name = pending.pop(0)
        key = name.lower()
        if key.startswith(("api-ms-", "ext-ms-")) or key in WINDOWS_SYSTEM_DLLS or key in copied:
            continue
        bundled = next((p for p in stage.iterdir()
                        if p.is_file() and p.name.lower() == key), None)
        source = bundled or candidates.get(key)
        if source is None:
            if any((windows / folder / name).is_file()
                   for folder in ("System32", "SysWOW64")):
                continue
            raise RuntimeError(f"unresolved Windows runtime DLL {name}; searched {dll_dirs}")
        target = stage / name
        if source.resolve() != target.resolve():
            shutil.copy2(source, target)
        copied[key] = target
        pending.extend(pe_imports(target, objdump))
    return sorted(path.name for path in copied.values())


def linux_dependencies(executable: Path) -> list[tuple[str, Path | None]]:
    output = capture(["ldd", str(executable)])
    found: dict[str, Path | None] = {}
    for line in output.splitlines():
        match = re.match(r"\s*(\S+)\s+=>\s+(\S+)", line)
        if match:
            name, location = match.groups()
            if location == "not":
                raise RuntimeError(f"unresolved Linux runtime dependency: {line.strip()}")
            found[name] = Path(location)
        else:
            match = re.match(r"\s*(\S+)\s+\(0x[0-9a-fA-F]+\)", line)
            if match:
                found[Path(match.group(1)).name] = None
    return sorted(found.items())


def copy_linux_runtime(stage: Path, executable: Path) -> tuple[list[str], list[str]]:
    bundled, system = [], []
    lib_dir = stage / "lib"
    lib_dir.mkdir(exist_ok=True)
    for name, resolved in linux_dependencies(executable):
        if (name in LINUX_SYSTEM_LIBS or name.startswith(LINUX_GRAPHICS_PREFIXES)
                or name.endswith("-linux-gnu.so.2") or resolved is None):
            system.append(name)
            continue
        target = lib_dir / resolved.name
        if not target.exists():
            shutil.copy2(resolved, target)
        bundled.append(target.name)
    return sorted(set(bundled)), sorted(set(system))


def verify_x64(binary: Path, target: str, objdump: str | None) -> None:
    if target == "windows-x64":
        if not objdump:
            raise RuntimeError("MinGW objdump not found; pass --objdump.")
        file_info = capture([objdump, "-f", str(binary)])
        if "pei-x86-64" not in file_info and "pe-x86-64" not in file_info:
            raise RuntimeError(f"expected a Windows x64 PE binary, got:\n{file_info}")
        return
    with binary.open("rb") as stream:
        header = stream.read(20)
    if len(header) < 20 or header[:4] != b"\x7fELF" or header[4] != 2 or header[5] != 1:
        raise RuntimeError("expected a 64-bit little-endian Linux ELF executable")
    if int.from_bytes(header[18:20], "little") != 62:
        raise RuntimeError("expected an x86_64 Linux ELF executable")


def write_speed_test(stage: Path, target: str) -> str:
    """A double-click test: the same match in both graphics settings, as fast as the computer can draw it."""
    runs = [f"--tier={tier} --bench 1800 --bench-report" for tier in ("laptop", "broadcast")]
    if target == "windows-x64":
        name = "SpeedTest.bat"
        text = ('@echo off\r\nsetlocal\r\npushd "%~dp0"\r\n'
                'echo Testing both graphics settings. This takes a minute or two. Please leave the window alone.\r\n'
                'echo Hurling 3D speed test > speed_test.txt\r\n'
                + "".join(f'hurling_3d.exe {run} 2>&1 | findstr /B /C:"BENCH" /C:"  " >> speed_test.txt\r\n' for run in runs)
                + 'echo Done. The results are in speed_test.txt.\r\nstart "" notepad speed_test.txt\r\npopd\r\n')
    else:
        name = "SpeedTest.sh"
        text = ('#!/bin/sh\nROOT=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)\ncd "$ROOT"\n'
                'echo "Hurling 3D speed test" > speed_test.txt\n'
                + "".join(f'./Hurling3D.sh {run} 2>&1 | grep -E "^(BENCH|  )" >> speed_test.txt\n' for run in runs)
                + 'cat speed_test.txt\n')
    (stage / name).write_text(text, encoding="utf-8", newline="")
    if target != "windows-x64":
        (stage / name).chmod(0o755)
    return name


def write_readme(stage: Path, target: str, system_libs: list[str], speed: str) -> None:
    if target == "windows-x64":
        launch = "Run Hurling3D.bat."
        install = "Extract the complete folder to a user-writable location; uninstall by closing the game and deleting that folder."
        smoke = "python smoke_test.py"
    else:
        launch = "Run ./Hurling3D.sh."
        install = "Extract the complete folder to a user-writable location (for example ~/.local/opt/hurling3d); uninstall by closing the game and deleting that folder."
        smoke = "python3 smoke_test.py"
    required = ", ".join(system_libs) if system_libs else "none reported"
    (stage / "README.txt").write_text(
        f"""Hurling 3D desktop package ({target})

{launch} {install}

The launcher starts in this folder, so the shipped rigged hurlers, helmets and
faceguards, hurleys, sliotar, kits, pitch textures, font and controller
mappings load without a repository checkout. Install to a user-writable folder:
settings, per-controller profiles, club files and season saves are written next
to the executable.

The game starts in its regular automatic quality tier in a 1280x720 resizable
window. Resize it with normal desktop controls; F11 toggles fullscreen and F2
switches between the Laptop and Broadcast graphics settings. Keyboard and
supported gamepads are available; connect a controller before launch for
automatic detection. F1 shows the controls.

To see how fast it runs here, run {speed}. It plays the same match in
both graphics settings and writes the results to speed_test.txt.

If Windows warns about an unknown publisher, that is because the game is not
signed: choose "More info", then "Run anyway".

Host operating-system graphics/runtime libraries: {required}

Run `{smoke}` to check packaged files, SHA-256 hashes, required hurling assets
and deterministic headless startup. Optional `--graphics` smoke needs a display.
""",
        encoding="utf-8",
    )


def package(args: argparse.Namespace) -> Path:
    target = args.platform
    if target == "windows-x64" and os.name != "nt":
        raise RuntimeError("Windows packaging must run on Windows.")
    if target == "linux-x64" and not sys.platform.startswith("linux"):
        raise RuntimeError("Linux packaging must run on Linux.")
    binary = args.binary.resolve()
    if not binary.is_file():
        raise RuntimeError(f"missing game executable: {binary}")
    verify_x64(binary, target, args.objdump)

    output = args.output.resolve()
    stage = output / f"hurling-3d-{target}"
    if stage.exists():
        shutil.rmtree(stage)
    stage.mkdir(parents=True)
    exe_name = "hurling_3d.exe" if target == "windows-x64" else "hurling_3d"
    exe_path = stage / exe_name
    shutil.copy2(binary, exe_path)
    assets_src, assets_dst = ROOT / "assets", stage / "assets"
    assets_dst.mkdir()
    absent = [name for name in REQUIRED_ASSETS if not (ROOT / name).is_file()]
    if absent:
        raise RuntimeError(f"required runtime assets missing: {', '.join(absent)}")
    asset_files = runtime_asset_files(assets_src)
    for source in asset_files:
        destination = assets_dst / source.relative_to(assets_src)
        destination.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(source, destination)
    for name in ("ASSET_PROVENANCE.md", "ASSET_PROVENANCE.json"):
        shutil.copy2(ROOT / name, stage / name)

    if target == "windows-x64":
        if not args.objdump:
            raise RuntimeError("MinGW objdump not found; pass --objdump.")
        bundled = copy_windows_runtime(
            stage, exe_path, [Path(p).resolve() for p in args.dll_dir], args.objdump
        )
        system = []
    else:
        bundled, system = copy_linux_runtime(stage, exe_path)

    launcher = "Hurling3D.bat" if target == "windows-x64" else "Hurling3D.sh"
    if target == "windows-x64":
        launcher_text = (
            '@echo off\r\nsetlocal\r\npushd "%~dp0"\r\n'
            'hurling_3d.exe %*\r\nset "RC=%ERRORLEVEL%"\r\n'
            'popd\r\nexit /b %RC%\r\n'
        )
    else:
        launcher_text = (
            '#!/bin/sh\nset -eu\nROOT=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)\n'
            'cd "$ROOT"\n'
            'if [ -d "$ROOT/lib" ]; then export LD_LIBRARY_PATH="$ROOT/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"; fi\n'
            'exec "$ROOT/hurling_3d" "$@"\n'
        )
    (stage / launcher).write_text(launcher_text, encoding="utf-8", newline="")
    if target == "linux-x64":
        (stage / launcher).chmod(0o755)
        exe_path.chmod(exe_path.stat().st_mode | 0o111)

    write_readme(stage, target, system, write_speed_test(stage, target))
    smoke_script = Path(__file__).with_name("package_smoke.py")
    shutil.copy2(smoke_script, stage / "smoke_test.py")
    runtime_asset_bytes = sum(
        (assets_dst / source.relative_to(assets_src)).stat().st_size for source in asset_files
    )
    metadata = {
        "application": "Hurling 3D",
        "platform": target,
        "architecture": "x86_64",
        "source_commit": git_value("rev-parse", "HEAD"),
        "source_version": args.version or git_value("rev-parse", "--short=12", "HEAD"),
        "raylib_version": args.raylib_version or "not recorded by this local toolchain",
        "compiler": args.compiler or "not recorded",
        "build_os": platform.platform(),
        "binary": exe_name,
        "bundled_runtime_libraries": bundled,
        "operating_system_runtime_libraries": system,
        "runtime_assets": [p.relative_to(stage).as_posix()
                           for p in sorted(assets_dst.rglob("*")) if p.is_file()],
        "runtime_assets_bytes": runtime_asset_bytes,
        "excluded_development_assets": [
            "assets/clip_*.png (generated animation preview sheets; not loaded by the game)"
        ],
        "rules_or_gameplay_modified": False,
    }
    manifest_path = stage / "release-manifest.json"
    manifest_path.write_text(json.dumps(metadata, indent=2) + "\n", encoding="utf-8")
    checksums = []
    for path in sorted(p for p in stage.rglob("*") if p.is_file()):
        checksums.append(f"{sha256(path)}  {path.relative_to(stage).as_posix()}")
    (stage / "SHA256SUMS").write_text("\n".join(checksums) + "\n", encoding="ascii")

    archive = output / (stage.name + (".zip" if target == "windows-x64" else ".tar.gz"))
    if archive.exists():
        archive.unlink()
    if target == "windows-x64":
        with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as bundle:
            for path in sorted(p for p in stage.rglob("*") if p.is_file()):
                bundle.write(path, Path(stage.name) / path.relative_to(stage))
    else:
        with tarfile.open(archive, "w:gz", compresslevel=9) as bundle:
            bundle.add(stage, arcname=stage.name)
    archive_hash = sha256(archive)
    archive.with_suffix(archive.suffix + ".sha256").write_text(
        f"{archive_hash}  {archive.name}\n", encoding="ascii"
    )

    print(f"Package directory: {stage}")
    print(f"Archive: {archive} ({archive.stat().st_size} bytes)")
    print(f"Archive SHA-256: {archive_hash}")
    print(f"Installed payload: {sum(p.stat().st_size for p in stage.rglob('*') if p.is_file())} bytes")
    print(f"Runtime assets: {runtime_asset_bytes} bytes across {len(asset_files)} files")
    print(f"Bundled runtime libraries: {', '.join(bundled) or 'none'}")
    print(f"Host runtime libraries: {', '.join(system) or 'none reported'}")

    if args.smoke:
        command = [sys.executable, str(stage / "smoke_test.py")]
        if args.graphics_smoke:
            command.append("--graphics")
        print(capture(command, cwd=stage), end="")
    return archive


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--platform", required=True, choices=("windows-x64", "linux-x64"))
    parser.add_argument("--binary", type=Path, required=True)
    parser.add_argument("--output", type=Path, default=ROOT / "dist")
    parser.add_argument("--dll-dir", action="append", default=[], help="Windows DLL source folder; repeatable")
    parser.add_argument("--objdump", default=shutil.which("objdump"))
    parser.add_argument("--version")
    parser.add_argument("--raylib-version")
    parser.add_argument("--compiler")
    parser.add_argument("--smoke", action="store_true")
    parser.add_argument("--graphics-smoke", action="store_true")
    args = parser.parse_args()
    try:
        package(args)
    except (OSError, RuntimeError, subprocess.CalledProcessError) as error:
        print(f"package error: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
