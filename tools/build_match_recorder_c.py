#!/usr/bin/env python3
"""Build (and optionally run) the deterministic software match recorders for
Gaelic Football 3D and Hurling 3D (#1030) on a clean checkout on Linux.

Why a separate rlsw binary?
  Desktop builds link OpenGL + GLFW + X11 and need a display. For software-rendered
  CI evidence and headless clean checkouts we link the *exact same* game frontend
  (src/main.c, stadium.c, sfx.c, pad.c) and *exact same* sim library built by the
  game's own Makefile (`make sim-lib`, with `-ffp-contract=off`) against raylib 6.2
  built with `PLATFORM=PLATFORM_MEMORY` (`GRAPHICS_API_OPENGL_SOFTWARE` = rlsw).
  rlsw renders into an in-memory framebuffer that our recorder reads directly via
  `swReadPixels` once per capture frame. Nothing sim-side is reimplemented.

Usage (from repo root of a clean checkout):
  # Build both software binaries into /tmp/cg_match_recorder (or --work-dir):
  python3 tools/build_match_recorder_c.py

  # Build and record a 3-second smoke per C game (outputs MP4 + manifest + traces):
  python3 tools/build_match_recorder_c.py --record all --out-dir /tmp/smoke \
      --record-seconds 3 --record-fps 15 --width 960 --height 540 --seed 424242

  # Full documented 60-second runs (opt-in, e.g. workflow_dispatch or locally):
  python3 tools/build_match_recorder_c.py --record all --out-dir /tmp/full60 \
      --record-seconds 60 --record-fps 15 --width 1280 --height 720 --seed 424242 --contact-sheet

Flags:
  --raylib-src DIR   Use an existing raylib checkout (must be tag 6.2 commit 02566453...).
  --work-dir DIR     Build output root (default: $TMPDIR/cg_match_recorder; outside repo so
                     binaries and raylib objects never dirty `git status`).
  --cc CC            C compiler (default: $CC or gcc).
  --jobs N           Parallel make jobs (default: min(4, cpu count)).
  --ffmpeg BIN       ffmpeg binary passed via FFMPEG/--ffmpeg when recording (default: $FFMPEG or ffmpeg).
"""
from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
RAYLIB_TAG = "6.2"
RAYLIB_COMMIT = "02566453880e06bec97f5b8160fa6fe1e98397ca"
RAYLIB_REPO = "https://github.com/raysan5/raylib.git"

GAMES = {
    "gaelic": {
        "dir": "Gaelic_Football_3d",
        "sim_lib": "build/libgaelic_sim.a",
        "bin_name": "gaelic_football",
        "extra_srcs": ["src/contact_ik.c"],
    },
    "hurling": {
        "dir": "Hurling_3d",
        "sim_lib": "build/libhurling_sim.a",
        "bin_name": "hurling_3d",
        "extra_srcs": ["src/audio_profile.c"],
    },
}


def run(cmd, cwd=None, env=None, check=True):
    r = subprocess.run(cmd, cwd=str(cwd) if cwd else None, env=env, capture_output=True, text=True)
    if check and r.returncode != 0:
        sys.stderr.write(f"Command failed ({r.returncode}): {' '.join(str(c) for c in cmd)}\n")
        if r.stdout:
            sys.stderr.write(r.stdout[-6000:] + "\n")
        if r.stderr:
            sys.stderr.write(r.stderr[-6000:] + "\n")
        raise SystemExit(1)
    return r


# Exact text of sw_texture_sample_nearest() in raylib 6.2 external/rlsw.h.
_RLSW_NEAREST_ORIG = """static void sw_texture_sample_nearest(float *SW_RESTRICT color, const sw_texture_t *SW_RESTRICT tex, float u, float v)
{
    int x, y;

#if RLSW_SUPPORT_NPOT_TEXTURE
    if (tex->sWrap == SW_REPEAT) x = (int)(sw_fract(u)*tex->width);
    else x = (int)(sw_saturate(u)*tex->width);

    if (tex->tWrap == SW_REPEAT) y = (int)(sw_fract(v)*tex->height);
    else y = (int)(sw_saturate(v)*tex->height);
#else
    if (tex->sWrap == SW_REPEAT) x = (int)(u*tex->width) & tex->wMinus1;
    else x = (int)(sw_saturate(u)*tex->width);

    if (tex->tWrap == SW_REPEAT) y = (int)(v*tex->height) & tex->hMinus1;
    else y = (int)(sw_saturate(v)*tex->height);
#endif

    tex->readColor(color, tex->pixels, y*tex->width + x);
}"""

# Upstream rlsw 6.2 nearest sampler computes x = (int)(sw_saturate(u)*tex->width) which equals
# tex->width when u == 1.0f (sw_saturate(1.0f) == 1.0f), and sw_fract(u) can round to 1.0f for
# tiny negative u under SW_REPEAT (similarly for y). Sampling tex->pixels[y*width + x] then reads
# up to a full row past the end of the texture's mmap'd pixel buffer and SIGSEGVs on page-aligned
# buffers (e.g. stadium pitchTex 3072x1946 where rows are exact page multiples). We never edit game
# sim or art: only build a local raylib work copy whose nearest sampler wraps/clamps into
# [0, width-1] x [0, height-1] exactly like sw_texture_sample_linear already does.
_RLSW_NEAREST_FIXED = """static void sw_texture_sample_nearest(float *SW_RESTRICT color, const sw_texture_t *SW_RESTRICT tex, float u, float v)
{
    /* #1030-rlsw-oob-fix: in-bounds nearest sampling for SW_CLAMP and SW_REPEAT. */
    if (tex->width <= 0 || tex->height <= 0 || tex->pixels == NULL) {
        color[0] = color[1] = color[2] = color[3] = 0.0f;
        return;
    }
    int x = (int)(u * tex->width);
    int y = (int)(v * tex->height);

    if (tex->sWrap == SW_REPEAT) { if (tex->width > 1) { x = x % tex->width; if (x < 0) x += tex->width; } else x = 0; }
    else x = sw_clamp_int(x, 0, tex->width - 1);

    if (tex->tWrap == SW_REPEAT) { if (tex->height > 1) { y = y % tex->height; if (y < 0) y += tex->height; } else y = 0; }
    else y = sw_clamp_int(y, 0, tex->height - 1);

    tex->readColor(color, tex->pixels, y*tex->width + x);
}"""


def patch_rlsw_work_copy(ray: Path) -> None:
    hdr = ray / "src" / "external" / "rlsw.h"
    if not hdr.is_file():
        raise SystemExit(f"Missing {hdr} in raylib source tree")
    text = hdr.read_text(encoding="utf-8")
    if "#1030-rlsw-oob-fix" in text:
        return  # idempotent
    if _RLSW_NEAREST_ORIG not in text:
        raise SystemExit(
            f"{hdr} does not contain the expected raylib {RAYLIB_TAG} sw_texture_sample_nearest body; "
            "refusing to guess a patch for a different raylib version."
        )
    hdr.write_text(text.replace(_RLSW_NEAREST_ORIG, _RLSW_NEAREST_FIXED, 1), encoding="utf-8")
    print(f"Patched in-work rlsw nearest-sampler bounds in {hdr} (#1030-rlsw-oob-fix)", flush=True)


def ensure_raylib(work: Path, jobs: int, cc: str, raylib_src: str | None, backend: str = "rlsw") -> Path:
    # Always build raylib in an isolated work directory outside the repo and never mutate a
    # caller-supplied --raylib-src checkout.
    # The two backends compile the same object names differently, so each gets its own tree.
    ray = work / (f"raylib-{RAYLIB_TAG}" if backend == "rlsw" else f"raylib-{RAYLIB_TAG}-{backend}")
    if raylib_src:
        src = Path(raylib_src).resolve()
        if not (src / "src" / "Makefile").is_file():
            raise SystemExit(f"--raylib-src {src} does not look like a raylib source tree")
        hr = run(["git", "-C", str(src), "rev-parse", "HEAD"], check=False)
        if hr.returncode == 0 and hr.stdout.strip() != RAYLIB_COMMIT:
            sys.stderr.write(
                f"WARNING: raylib checkout {src} is at {hr.stdout.strip()}, expected {RAYLIB_COMMIT}. "
                "Continuing because --raylib-src was explicitly supplied.\n"
            )
        if src != ray:
            if ray.exists():
                shutil.rmtree(ray)
            shutil.copytree(src, ray, ignore=shutil.ignore_patterns(".git", "*.o", "*.a"))
    else:
        need_clone = True
        if (ray / "src" / "Makefile").is_file():
            hr = run(["git", "-C", str(ray), "rev-parse", "HEAD"], check=False)
            if hr.returncode == 0 and hr.stdout.strip() == RAYLIB_COMMIT:
                need_clone = False
            else:
                shutil.rmtree(ray)
        elif ray.exists():
            shutil.rmtree(ray)
        if need_clone:
            print(f"Cloning raylib tag {RAYLIB_TAG} ({RAYLIB_COMMIT[:12]}) into {ray} ...", flush=True)
            run(["git", "clone", "--depth", "1", "--branch", RAYLIB_TAG, RAYLIB_REPO, str(ray)])
        hr = run(["git", "-C", str(ray), "rev-parse", "HEAD"])
        if hr.stdout.strip() != RAYLIB_COMMIT:
            raise SystemExit(f"raylib tag {RAYLIB_TAG} resolved to {hr.stdout.strip()}, expected pinned {RAYLIB_COMMIT}")

    if backend == "rlsw":
        patch_rlsw_work_copy(ray)
    src_dir = ray / "src"
    lib = src_dir / "libraylib.a"
    # Always clean first: raylib's Makefile does not vary object names by PLATFORM, so incremental
    # builds over a desktop PLATFORM_DESKTOP tree would reuse rcore.o compiled for GLFW/X11.
    run(["make", "-C", str(src_dir), "clean"], check=False)
    platform = "PLATFORM_MEMORY" if backend == "rlsw" else "PLATFORM_DESKTOP"
    # raylib 6.x turned JPEG loading off by default (5.5 had it on). gaelic_player.glb stores its skin as
    # JPEG, so without this every Gaelic player is recorded with plain white skin (#1049).
    cflags = ["-DSUPPORT_FILEFORMAT_JPG=1"]
    if backend == "rlsw":
        # #1049: rlsw returns BGRA by default, but the recorder hands ffmpeg RGBA. Without this, red and
        # blue are swapped in every video.
        cflags.append("-DRLSW_FRAMEBUFFER_OUTPUT_BGRA=false")
    mk = ["make", "-C", str(src_dir), f"PLATFORM={platform}", f"CC={cc}", f"-j{jobs}",
          "CUSTOM_CFLAGS=" + " ".join(cflags)]
    r = run(mk, check=False)
    if r.returncode != 0:
        sys.stderr.write(r.stdout[-6000:] + "\n" + r.stderr[-6000:] + "\n")
        raise SystemExit(f"Failed to build raylib {RAYLIB_TAG} with PLATFORM={platform}")
    if not lib.is_file():
        raise SystemExit(f"raylib {platform} build did not produce {lib}")
    ar_t = run(["ar", "t", str(lib)]).stdout.split()
    if "rcore.o" not in ar_t or ("rglfw.o" in ar_t) != (backend == "gl"):
        raise SystemExit(f"Unexpected libraylib.a objects {ar_t} for backend {backend}")
    if "stbi__jpeg" not in run(["nm", str(lib)]).stdout:
        raise SystemExit(f"raylib {platform} was built without JPEG loading; player skin would be white (#1049)")
    return ray


def build_game(key: str, work: Path, ray: Path, jobs: int, cc: str, backend: str = "rlsw") -> Path:
    info = GAMES[key]
    gdir = ROOT / info["dir"]
    net_objs = ["build/sim/netplay.o", "build/sim/netplay_ws.o"]
    run(["make", f"-j{jobs}", "sim-lib", *net_objs], cwd=gdir)
    out_bin = work / "bin" / f"{info['bin_name']}_{backend}"
    out_bin.parent.mkdir(parents=True, exist_ok=True)

    incs = [
        f"-I{ray / 'src'}",
        "-Isrc",
        "-I../shared/gaa",
        "-I../shared/sports_core",
        "-I../shared/arena_motion",
        "-I../shared/netplay/c",
    ]
    cmd = [
        cc, "-std=c99", "-O2", "-Wall", "-Wextra", "-ffp-contract=off", "-Wno-sign-compare", "-Wno-unused-parameter",
        *(["-DPLATFORM_MEMORY", "-DGRAPHICS_API_OPENGL_SOFTWARE"] if backend == "rlsw" else []),
        *incs, "src/main.c", *info["extra_srcs"],
        *([str(ROOT / "tools" / "rlsw_soft_compat.c")] if backend == "rlsw" else []),
        *net_objs, info["sim_lib"],
        str(ray / "src" / "libraylib.a"), *(["-lGL", "-lX11", "-lrt"] if backend == "gl" else []),
        "-lm", "-lpthread", "-ldl",
        "-o", str(out_bin),
    ]
    r = run(cmd, cwd=gdir, check=False)
    if r.returncode != 0:
        sys.stderr.write(r.stderr[-10000:] + "\n")
        raise SystemExit(f"Failed to compile {backend} recorder for {key}")
    return out_bin


def check_manifest_python(mpath: Path, require_complete: bool = True) -> list[str]:
    errs: list[str] = []
    try:
        m = json.loads(mpath.read_text())
    except Exception as e:  # noqa: BLE001
        return [f"manifest not readable JSON: {e}"]
    for k in ("schemaVersion", "repoSha", "sport", "scenarioId", "cameraPathId", "mode", "artifacts", "missing"):
        if k not in m:
            errs.append(f"missing schema key {k}")
    if m.get("humanReview") != "pending" or m.get("humanReviewApproved") is not False:
        errs.append("humanReview must be 'pending' and humanReviewApproved false")
    if m.get("continuousUnedited") is not True:
        errs.append("continuousUnedited must be true")
    if require_complete:
        if m.get("complete") is not True or m.get("missing"):
            errs.append(f"incomplete manifest: complete={m.get('complete')} missing={m.get('missing')}")
        if m.get("simTicks") != m.get("requestedSimTicks") or not m.get("simTicks"):
            errs.append(f"simTicks mismatch: {m.get('simTicks')} != {m.get('requestedSimTicks')}")
        if m.get("decodedFrames") != m.get("capturedFrames") or not m.get("capturedFrames"):
            errs.append(f"decoded/captured mismatch: {m.get('decodedFrames')} vs {m.get('capturedFrames')}")
        for k in ("simTraceSha256", "eventTraceSha256"):
            v = m.get(k, "")
            if not isinstance(v, str) or len(v) != 64 or not all(c in "0123456789abcdef" for c in v):
                errs.append(f"{k} not 64-hex")
        ah = m.get("assetHashes") or {}
        if not ah or any(not isinstance(v, str) or len(v) != 64 for v in ah.values()):
            errs.append("assetHashes missing or not 64-hex values")
    return errs


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--game", choices=["gaelic", "hurling", "all"], default="all", help="which C game(s) to build")
    ap.add_argument("--work-dir", default=str(Path(tempfile.gettempdir()) / "cg_match_recorder"))
    ap.add_argument("--backend", choices=["gl", "rlsw"], default="rlsw",
                    help="gl: the game's normal desktop OpenGL build, needs an X display (use xvfb-run) and is the only "
                         "one fit for visual review; rlsw: no display needed, no shaders, traces and smoke tests only (#1049)")
    ap.add_argument("--raylib-src", default=os.environ.get("RAYLIB_SRC") or None)
    ap.add_argument("--cc", default=os.environ.get("CC") or "gcc")
    ap.add_argument("--jobs", type=int, default=min(4, os.cpu_count() or 2))
    ap.add_argument("--record", choices=["gaelic", "hurling", "all"], default=None,
                    help="record software AI-vs-AI MP4s right after building (serially)")
    ap.add_argument("--out-dir", default=None, help="output directory for --record MP4s/manifests")
    ap.add_argument("--record-seconds", type=float, default=None)
    ap.add_argument("--record-ticks", type=int, default=None)
    ap.add_argument("--record-fps", type=int, default=15)
    ap.add_argument("--width", type=int, default=960)
    ap.add_argument("--height", type=int, default=540)
    ap.add_argument("--seed", type=int, default=424242)
    ap.add_argument("--camera-policy", choices=["legacy", "broadcast"], default="legacy")
    ap.add_argument("--contact-sheet", action="store_true", help="also write <mp4>.contact.jpg via ffmpeg tile filter")
    ap.add_argument("--timestamped-frames", action="store_true", help="also extract 8 timestamped PNGs per clip")
    ap.add_argument("--ffmpeg", default=None)
    args = ap.parse_args()

    if not args.ffmpeg:
        args.ffmpeg = os.environ.get("FFMPEG") or shutil.which("ffmpeg") or ""
        if not args.ffmpeg:
            try:
                import imageio_ffmpeg  # type: ignore
                args.ffmpeg = imageio_ffmpeg.get_ffmpeg_exe()
            except Exception:  # noqa: BLE001
                args.ffmpeg = "ffmpeg"
    work = Path(args.work_dir).resolve()
    work.mkdir(parents=True, exist_ok=True)
    which = ["gaelic", "hurling"] if args.game == "all" else [args.game]

    built: dict[str, Path | None] = {}
    # Raylib is built once shared by all selected games.
    ray = ensure_raylib(work, args.jobs, args.cc, args.raylib_src, args.backend)
    for key in which:
        built[key] = build_game(key, work, ray, args.jobs, args.cc, args.backend)
        print(f"BUILT {key}: {built[key]}", flush=True)

    rc_all = 0
    results = {}
    if args.record:
        rkeys = ["gaelic", "hurling"] if args.record == "all" else [args.record]
        out_dir = Path(args.out_dir or (work / "recordings")).resolve()
        out_dir.mkdir(parents=True, exist_ok=True)
        # Never run more than 1 recording at a time: shared 2-CPU/limited-RAM runners stay predictable.
        for key in rkeys:
            if built.get(key) is None:
                built[key] = build_game(key, work, ray, args.jobs, args.cc, args.backend)
            gdir = ROOT / GAMES[key]["dir"]
            mp4 = out_dir / f"{key}_{int(round((args.record_seconds or 60.0)))}s_seed{args.seed}_{args.record_fps}fps.mp4"
            cmd = [
                str(built[key]), "--record-match", str(mp4),
                "--record-fps", str(args.record_fps),
                "--record-width", str(args.width), "--record-height", str(args.height),
                "--seed", str(args.seed), "--record-camera", args.camera_policy,
                "--ffmpeg", args.ffmpeg,
            ]
            if args.record_ticks is not None:
                cmd += ["--record-ticks", str(args.record_ticks)]
            elif args.record_seconds is not None:
                cmd += ["--record-seconds", str(args.record_seconds)]
            if args.contact_sheet:
                cmd += ["--record-contact-sheet"]
            if args.timestamped_frames:
                frames_dir = out_dir / f"{mp4.stem}_stills"
                cmd += ["--record-frames", str(frames_dir)]
            env = dict(os.environ)
            ff_dir = str(Path(args.ffmpeg).resolve().parent) if os.path.sep in args.ffmpeg else ""
            if ff_dir:
                env["PATH"] = ff_dir + os.pathsep + env.get("PATH", "")
            env["FFMPEG"] = args.ffmpeg
            t0 = time.time()
            r = subprocess.run(cmd, cwd=str(gdir), env=env, text=True, capture_output=True, timeout=None)
            dt = time.time() - t0
            mpath = Path(str(mp4) + ".manifest.json")
            perrs = check_manifest_python(mpath, require_complete=(r.returncode == 0))
            m = json.loads(mpath.read_text()) if mpath.is_file() else {}
            # Also run the canonical schema validator when node is present.
            node_errs = []
            if shutil.which("node"):
                vargs = ["node", str(ROOT / "shared" / "acceptance" / "validate_capture_manifest.mjs")]
                if r.returncode == 0:
                    vargs.append("--complete")
                vargs.append(str(mpath))
                vr = subprocess.run(vargs, cwd=str(ROOT), capture_output=True, text=True)
                if vr.returncode != 0:
                    node_errs.append(vr.stderr.strip() or vr.stdout.strip())
            ok = r.returncode == 0 and not perrs and not node_errs
            if not ok:
                rc_all = r.returncode if r.returncode != 0 else 1
            print(
                f"RECORD {key}: ok={ok} rc={r.returncode} wall={dt:.1f}s ticks={m.get('simTicks')}/{m.get('requestedSimTicks')} "
                f"decoded={m.get('decodedFrames')} unique={m.get('uniqueFrames')} dup={m.get('duplicateFrames')} "
                f"encFps={m.get('actualEncodedFps')} uFps={m.get('uniqueCadenceFps')} simSha={(m.get('simTraceSha256') or '')[:16]}...",
                flush=True,
            )
            if perrs:
                print("  manifest errors:", perrs, flush=True)
            if node_errs:
                print("  schema validator:", node_errs, flush=True)
            if r.returncode != 0 and (gdir / "assets").is_dir():
                print("  recorder stderr tail:", (r.stderr or "")[-800:], flush=True)
            results[key] = {
                "mp4": str(mp4), "manifest": str(mpath), "returncode": r.returncode, "ok": ok,
                "wallSeconds": round(dt, 3), "simTraceSha256": m.get("simTraceSha256"),
                "eventTraceSha256": m.get("eventTraceSha256"), "simTicks": m.get("simTicks"),
            }
        print("SUMMARY " + json.dumps(results), flush=True)
    return rc_all


if __name__ == "__main__":
    raise SystemExit(main())
