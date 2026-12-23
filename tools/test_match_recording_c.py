#!/usr/bin/env python3
"""Deterministic recorder contract tests for Gaelic Football 3D and Hurling 3D (#1030).

Runs the compiled rlsw software frontend binaries (built by
tools/build_match_recorder_c.py) and verifies:
  1. Config errors -> exit 2, RECORD_MATCH_CONFIG_ERROR on stderr, ZERO files created.
  2. Runtime ceilings (wall-time safety ceiling, disk-space floor) -> non-zero (exit 1),
     partial/failed manifest with complete:false, non-empty specific missing[],
     humanReview:"pending", humanReviewApproved:false, continuousUnedited:true,
     and validator accepts the partial manifest shape (without --complete).
  3. Same seed & duration reproduce byte-identical simTraceSha256 and eventTraceSha256
     even when capture fps changes (10 vs 15) and extra wall-clock delay is injected,
     and when camera policy changes from legacy to broadcast.
  4. Complete manifests validate against shared/acceptance/schema/capture.schema.json
     via node shared/acceptance/validate_capture_manifest.mjs --complete (also run
     standalone on every manifest for error propagation).

Usage:
  python3 tools/test_match_recording_c.py --gaelic-bin /path/to/gaelic_football_rlsw \
      --hurling-bin /path/to/hurling_3d_rlsw --ffmpeg /path/to/ffmpeg [--sport all|gaelic|hurling]
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
VALIDATOR = ROOT / "shared" / "acceptance" / "validate_capture_manifest.mjs"


def sha256_file(p: Path) -> str:
    h = hashlib.sha256()
    with p.open("rb") as f:
        for chunk in iter(lambda: f.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def run_validator(manifest: Path, require_complete: bool) -> None:
    if not VALIDATOR.is_file() or not shutil_which_node():
        return
    cmd = ["node", str(VALIDATOR)]
    if require_complete:
        cmd.append("--complete")
    cmd.append(str(manifest))
    r = subprocess.run(cmd, cwd=str(ROOT), capture_output=True, text=True)
    if r.returncode != 0:
        raise AssertionError(f"capture.schema validator failed for {manifest}:\n{r.stdout}\n{r.stderr}")


def shutil_which_node() -> str | None:
    from shutil import which
    return which("node")


def run_recorder(binary: Path, game_dir: Path, ffmpeg: str, args: list[str], timeout_s: int = 600) -> subprocess.CompletedProcess:
    env = dict(os.environ)
    env["FFMPEG"] = ffmpeg
    ff_p = Path(ffmpeg)
    if ff_p.is_absolute():
        env["PATH"] = str(ff_p.parent) + os.pathsep + env.get("PATH", "")
    return subprocess.run(
        [str(binary), *args], cwd=str(game_dir), env=env,
        capture_output=True, text=True, timeout=timeout_s,
    )


def test_game(sport_key: str, binary: Path, ffmpeg: str) -> None:
    game_name = "Gaelic_Football_3d" if sport_key == "gaelic" else "Hurling_3d"
    gdir = ROOT / game_name
    print(f"\n=== Testing {game_name} recorder ({binary}) ===", flush=True)
    with tempfile.TemporaryDirectory(prefix=f"mrec_test_{sport_key}_") as td:
        tmp = Path(td)

        # 1) Config errors must exit 2 BEFORE InitWindow or any file creation.
        bad_cases = [
            ["--record-fps", "17"],                     # 17 does not divide 60
            ["--record-fps", "0"],
            ["--record-width", "641"],                  # odd width
            ["--record-height", "0"],
            ["--record-seconds", "2", "--record-ticks", "60"],  # mutually exclusive
            ["--record-seconds", "0"],
            ["--record-ticks", "0"],
            ["--record-ticks", "-5"],
            ["--seed", "notanumber"],
            ["--record-camera", "sideways"],
            ["--record-home", "999999"],
            ["--record-max-wall-seconds", "0"],
        ]
        for i, extra in enumerate(bad_cases):
            cdir = tmp / f"bad_{i}"
            cdir.mkdir()
            mp4 = cdir / "should_not_exist.mp4"
            r = run_recorder(binary, gdir, ffmpeg, ["--record-match", str(mp4), *extra], timeout_s=60)
            assert r.returncode == 2, (
                f"{game_name} config case {extra} exited {r.returncode} (expected 2).\n"
                f"stderr tail: {r.stderr[-500:]}\nstdout tail: {r.stdout[-500:]}"
            )
            assert "RECORD_MATCH_CONFIG_ERROR" in r.stderr, f"missing config error tag for {extra}: {r.stderr[-300:]}"
            created = [p for p in cdir.rglob("*") if p.is_file()]
            assert not created, f"config error {extra} created files: {created}"
        print(f"  [ok] {len(bad_cases)} config-error cases exited 2 with RECORD_MATCH_CONFIG_ERROR and 0 files", flush=True)

        # 2) Safety ceilings produce explicit partial/failed runs (exit 1, complete:false, missing[] non-empty).
        ceil_cases = [
            ("wall_ceiling", ["--record-seconds", "30", "--record-fps", "15", "--record-max-wall-seconds", "0.2"], "wall"),
            ("disk_floor", ["--record-seconds", "2", "--record-fps", "15", "--record-min-free-mb", "100000000"], "disk"),
        ]
        for label, extra, kw in ceil_cases:
            odir = tmp / label
            odir.mkdir()
            mp4 = odir / f"{label}.mp4"
            r = run_recorder(binary, gdir, ffmpeg, ["--record-match", str(mp4), *extra], timeout_s=120)
            assert r.returncode == 1, f"{label}: expected exit 1, got {r.returncode} (stderr {r.stderr[-300:]})"
            mpath = Path(str(mp4) + ".manifest.json")
            assert mpath.is_file(), f"{label}: manifest not written"
            m = json.loads(mpath.read_text())
            assert m["complete"] is False and m["exitCode"] == 1
            assert isinstance(m["missing"], list) and len(m["missing"]) > 0, f"{label}: missing[] empty on failure"
            assert any(kw in s.lower() for s in m["missing"]), f"{label}: missing[] lacks specific reason: {m['missing']}"
            assert m["humanReview"] == "pending" and m["humanReviewApproved"] is False
            assert m["continuousUnedited"] is True
            assert m["simTicks"] < m["requestedSimTicks"]
            run_validator(mpath, require_complete=False)
        print("  [ok] wall-clock ceiling and disk-space floor both aborted honestly (exit 1, complete:false, non-empty missing[])", flush=True)

        # 3) Determinism across capture fps, wall-clock delay and camera policy (same sim config & seed).
        runs = [
            ("fps10", ["--record-fps", "10"]),
            ("fps15_delay", ["--record-fps", "15", "--record-wall-delay-ms", "80"]),
            ("cam_broadcast", ["--record-fps", "15", "--record-camera", "broadcast"]),
        ]
        out = {}
        for label, extra in runs:
            odir = tmp / label
            odir.mkdir()
            mp4 = odir / f"{label}.mp4"
            args = [
                "--record-match", str(mp4), "--record-seconds", "2", "--seed", "777777",
                "--record-width", "640", "--record-height", "360", "--ffmpeg", ffmpeg,
            ] + extra
            if label == "cam_broadcast":
                args += ["--record-contact-sheet", "--record-frames", str(odir / "stills")]
            r = run_recorder(binary, gdir, ffmpeg, args, timeout_s=600)
            assert r.returncode == 0, f"{label} failed rc={r.returncode}:\nstderr={r.stderr[-1000:]}\nstdout={r.stdout[-1000:]}"
            # #1049: a texture raylib cannot decode only logs a warning and draws white.
            log = r.stdout + r.stderr
            assert "MODEL: " in log, f"{label}: no raylib model log, cannot tell whether textures loaded"
            assert "IMAGE: Failed to load" not in log, f"{label}: a texture failed to load, so models are drawn untextured"
            mpath = Path(str(mp4) + ".manifest.json")
            m = json.loads(mpath.read_text())
            run_validator(mpath, require_complete=True)
            assert m["complete"] is True and m["missing"] == []
            assert m["simTicks"] == 120 and m["simulatedMatchSeconds"] == 2.0 and m["ticksPerFrame"] * m["requestedFps"] == 60
            assert m["capturedFrames"] == 120 // m["ticksPerFrame"]
            assert m["decodedFrames"] == m["capturedFrames"] and m["uniqueFrames"] + m["duplicateFrames"] == m["decodedFrames"]
            assert abs(m["actualEncodedFps"] - m["requestedFps"]) < 0.05, f"{label}: actualEncodedFps={m['actualEncodedFps']} != {m['requestedFps']}"
            # Trace files exist and sim trace has exactly 1 line per 60Hz sim tick.
            tpath = Path(m["tracePath"])
            lines = tpath.read_text().splitlines()
            assert len(lines) == m["simTicks"], f"{label}: trace lines {len(lines)} != simTicks {m['simTicks']}"
            assert sha256_file(tpath) == m["simTraceSha256"]
            assert sha256_file(Path(m["eventTracePath"])) == m["eventTraceSha256"]
            assert mp4.is_file() and mp4.stat().st_size > 1000
            # #1049: the picture must be the real game, end to end (probe + kit colours decoded from the MP4).
            pr = m["renderProbe"]
            assert pr["channelOrderOk"] is True, f"{label}: render probe colours wrong: {pr}"
            assert pr["shadersActive"] is ("rlsw" not in m["renderer"]), f"{label}: shadersActive {pr} vs renderer {m['renderer']}"
            check_kit_swatch(sport_key, mp4, ffmpeg, m["width"], m["height"])
            video_arts = [a for a in m["artifacts"] if a.get("kind") == "video"]
            assert video_arts and Path(video_arts[0]["path"]) == mp4
            assert video_arts[0].get("sha256") == sha256_file(mp4)
            # Asset hashes match the real tracked GLBs on disk.
            assert len(m["assetHashes"]) >= 2
            for rel_key, sh in m["assetHashes"].items():
                fp = ROOT / rel_key
                assert fp.is_file(), f"{label}: assetHashes key {rel_key} not a file in repo"
                assert sha256_file(fp) == sh, f"{label}: asset hash mismatch for {rel_key}"
            if label == "cam_broadcast":
                cs = m.get("contactSheetPath", "")
                assert cs and Path(cs).is_file() and Path(cs).stat().st_size > 1000, "requested contact sheet missing"
                stills = list((odir / "stills").glob("*.png"))
                assert len(stills) == 8 and all(p.stat().st_size > 500 for p in stills), f"expected 8 stills, got {stills}"
            out[label] = m
            print(f"  [run] {label}: fps={m['requestedFps']} frames={m['capturedFrames']} unique={m['uniqueFrames']} "
                  f"uFps={m['uniqueCadenceFps']:.2f} wall={m['wallClockSeconds']:.1f}s simSha={m['simTraceSha256'][:16]}...", flush=True)

        ref = out["fps10"]
        for label in ("fps15_delay", "cam_broadcast"):
            o = out[label]
            assert o["simTraceSha256"] == ref["simTraceSha256"], f"{label} simTraceSha256 differs from fps10 despite same seed!"
            assert o["eventTraceSha256"] == ref["eventTraceSha256"], f"{label} eventTraceSha256 differs from fps10 despite same seed!"
        assert out["fps10"]["requestedFps"] != out["fps15_delay"]["requestedFps"]
        assert out["cam_broadcast"]["cameraPathId"] != out["fps15_delay"]["cameraPathId"]
        print("  [ok] simTraceSha256 & eventTraceSha256 identical across fps (10 vs 15), +80ms wall delay per frame, and camera policy", flush=True)


# Away-team swatch on the spectator score bug: River County is royal blue, Red Valley is red.
AWAY_KIT = {"gaelic": (26, 108, 214), "hurling": (196, 26, 38)}
AWAY_SWATCH_XY = (20, 38)


def check_kit_swatch(sport_key: str, mp4: Path, ffmpeg: str, w: int, h: int) -> None:
    """Decode the last frame of the MP4 and compare the away kit swatch with the colour in main.c."""
    r = subprocess.run([ffmpeg, "-v", "error", "-i", str(mp4), "-f", "rawvideo", "-pix_fmt", "rgb24", "-"], capture_output=True)
    n = w * h * 3
    assert r.returncode == 0 and len(r.stdout) >= n, f"could not decode {mp4}: {r.stderr[-300:]!r}"
    frame = r.stdout[-n:]
    x, y = AWAY_SWATCH_XY
    px = tuple(frame[(y * w + x) * 3 + c] for c in range(3))
    want = AWAY_KIT[sport_key]
    dist = lambda a, b: sum(abs(i - j) for i, j in zip(a, b))  # noqa: E731
    assert dist(px, want) < dist(px, want[::-1]) and dist(px, want) < 120, (
        f"{sport_key}: away kit swatch reads {px}, expected about {want} (swapped would be {want[::-1]})")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--sport", choices=["all", "gaelic", "hurling"], default="all")
    ap.add_argument("--gaelic-bin", default=str(Path(tempfile.gettempdir()) / "cg_match_recorder" / "bin" / "gaelic_football_rlsw"))
    ap.add_argument("--hurling-bin", default=str(Path(tempfile.gettempdir()) / "cg_match_recorder" / "bin" / "hurling_3d_rlsw"))
    ap.add_argument("--ffmpeg", default=os.environ.get("FFMPEG") or None)
    args = ap.parse_args()

    ffmpeg = args.ffmpeg
    if not ffmpeg:
        import shutil
        ffmpeg = shutil.which("ffmpeg") or ""
    if not ffmpeg:
        try:
            import imageio_ffmpeg  # type: ignore
            ffmpeg = imageio_ffmpeg.get_ffmpeg_exe()
        except Exception:  # noqa: BLE001
            ffmpeg = "ffmpeg"
    print(f"Using ffmpeg: {ffmpeg}", flush=True)

    targets = []
    if args.sport in ("all", "gaelic"):
        targets.append(("gaelic", Path(args.gaelic_bin)))
    if args.sport in ("all", "hurling"):
        targets.append(("hurling", Path(args.hurling_bin)))
    for sport_key, b in targets:
        if not b.is_file():
            raise SystemExit(f"Missing recorder binary {b} (build it with tools/build_match_recorder_c.py)")
        test_game(sport_key, b.resolve(), ffmpeg)
    print("\nALL C MATCH RECORDING CONTRACT TESTS PASSED", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
