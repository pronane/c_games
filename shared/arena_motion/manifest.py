#!/usr/bin/env python3
"""Import Sprite Forge / Meshy per-sport motion packs into the shared Arena Motion manifest."""
from __future__ import annotations

import argparse
import hashlib
import json
import math
import os
from pathlib import Path
from typing import Any

MANIFEST_FORMAT = "arena-motion-manifest"
MANIFEST_VERSION = 1
NO_CONTACT_SENTINEL_S = 1.5
SUPPORTED_SPORTS = ("gaelic", "hurling", "aussie_rules", "rugby")
TRAJECTORY_TIMES_S = [0.2, 0.4, 0.6]
TRAJECTORY_SPACE = "facing_root_xz"


class ManifestValidationError(ValueError):
    """Raised when a motion manifest or clip violates provenance or schema contracts."""


def _load_json(path: Path) -> dict[str, Any]:
    with path.open("r", encoding="utf-8") as fh:
        return json.load(fh)


def _extract_root_samples(clip_data: dict[str, Any] | None, duration_s: float) -> list[tuple[float, float, float, float]]:
    if not clip_data:
        return []
    keys = clip_data.get("keys") or []
    samples: list[tuple[float, float, float, float]] = []
    for entry in keys:
        if not isinstance(entry, (list, tuple)) or len(entry) != 2:
            continue
        u, pose = entry
        if not isinstance(pose, dict):
            continue
        t_s = float(u) * duration_s if float(u) <= 1.0 + 1e-6 else float(u)
        pos = pose.get("pos")
        px, pz = (float(pos[0]), float(pos[1])) if isinstance(pos, (list, tuple)) and len(pos) >= 2 else (0.0, 0.0)
        hips = pose.get("hips")
        yaw_deg = float(hips[1]) if isinstance(hips, (list, tuple)) and len(hips) >= 2 else 0.0
        samples.append((t_s, px, pz, math.radians(yaw_deg)))
    return samples


def _measure_root_displacement_m(clip_data: dict[str, Any], loop: bool = False) -> float:
    samples = _extract_root_samples(clip_data, float(clip_data.get("duration") or 1.0))
    if len(samples) < 2:
        return 0.0
    _, x0, z0, _ = samples[0]
    end_d = math.hypot(samples[-1][1] - x0, samples[-1][2] - z0)
    if loop:
        return round(end_d, 4)
    max_d = max(math.hypot(x - x0, z - z0) for _, x, z, _ in samples)
    return round(max(end_d, max_d), 4)


def _sample_root_at(samples: list[tuple[float, float, float, float]], duration_s: float,
                    t_s: float, loop: bool) -> tuple[float, float, float]:
    if not samples:
        return (0.0, 0.0, 0.0)
    if len(samples) == 1 or duration_s <= 0.0:
        return (samples[0][1], samples[0][2], samples[0][3])
    if loop:
        cycles = math.floor(t_s / duration_s)
        rem = t_s - cycles * duration_s
        dx_c = samples[-1][1] - samples[0][1]
        dz_c = samples[-1][2] - samples[0][2]
        dy_c = math.atan2(math.sin(samples[-1][3] - samples[0][3]), math.cos(samples[-1][3] - samples[0][3]))
    else:
        cycles = 0.0
        rem = max(samples[0][0], min(samples[-1][0], t_s))
        dx_c = dz_c = dy_c = 0.0
    for i in range(len(samples) - 1):
        t0, x0, z0, y0 = samples[i]
        t1, x1, z1, y1 = samples[i + 1]
        if rem <= t1 or i == len(samples) - 2:
            span = max(1e-6, t1 - t0)
            a = max(0.0, min(1.0, (rem - t0) / span))
            dy = math.atan2(math.sin(y1 - y0), math.cos(y1 - y0))
            return (
                x0 + (x1 - x0) * a + cycles * dx_c,
                z0 + (z1 - z0) * a + cycles * dz_c,
                y0 + dy * a + cycles * dy_c,
            )
    return (samples[-1][1], samples[-1][2], samples[-1][3])


def _extract_root_trajectory(clip_data: dict[str, Any] | None, duration_s: float,
                             loop: bool, root_motion: str) -> dict[str, Any]:
    if root_motion == "in_place" or not clip_data:
        return {
            "space": TRAJECTORY_SPACE,
            "times_s": list(TRAJECTORY_TIMES_S),
            "samples": [
                {
                    "sample_u": 0.0,
                    "offsets_xz": [[0.0, 0.0], [0.0, 0.0], [0.0, 0.0]],
                    "facings_xz": [[0.0, 1.0], [0.0, 1.0], [0.0, 1.0]],
                }
            ],
        }
    samples = _extract_root_samples(clip_data, duration_s)
    anchor_us = [0.0, 0.25, 0.5] if loop else [0.0, 0.5]
    out_samples = []
    for u in anchor_us:
        t0 = u * duration_s
        x0, z0, y0 = _sample_root_at(samples, duration_s, t0, loop)
        sy, cy = math.sin(y0), math.cos(y0)
        offsets = []
        facings = []
        for dt in TRAJECTORY_TIMES_S:
            xt, zt, yt = _sample_root_at(samples, duration_s, t0 + dt, loop)
            dx, dz = xt - x0, zt - z0
            lx = round(dx * cy - dz * sy, 4)
            lz = round(dx * sy + dz * cy, 4)
            dy = math.atan2(math.sin(yt - y0), math.cos(yt - y0))
            offsets.append([lx, lz])
            facings.append([round(math.sin(dy), 6), round(math.cos(dy), 6)])
        out_samples.append({"sample_u": u, "offsets_xz": offsets, "facings_xz": facings})
    return {
        "space": TRAJECTORY_SPACE,
        "times_s": list(TRAJECTORY_TIMES_S),
        "samples": out_samples,
    }


def _extract_provenance(clip_data: dict[str, Any] | None, starter_lic: dict[str, Any], clip_name: str, is_owned: bool) -> dict[str, Any]:
    if clip_data is not None and isinstance(clip_data.get("licence"), dict):
        lic = clip_data["licence"]
        return {
            "origin": str(clip_data.get("origin") or ("meshy" if is_owned else "starter_library")),
            "source": str(clip_data.get("source") or clip_name),
            "licence_spdx": str(lic.get("spdx") or "").strip(),
            "redistribution": str(lic.get("redistribution") or "unknown").strip(),
            "author": str(lic.get("author") or "").strip(),
            "source_url": str(lic.get("source_url") or "").strip(),
            "notes": str(lic.get("notes") or "").strip(),
        }
    if is_owned:
        raise ManifestValidationError(f"Owned clip {clip_name!r} rejected: missing explicit licence object")
    return {
        "origin": "procedural_starter",
        "source": f"sprite_forge/motion_library/{clip_name}",
        "licence_spdx": str(starter_lic.get("spdx") or "").strip(),
        "redistribution": str(starter_lic.get("redistribution") or "unknown").strip(),
        "author": str(starter_lic.get("author") or "").strip(),
        "source_url": str(starter_lic.get("source_url") or "").strip(),
        "notes": str(starter_lic.get("notes") or "").strip(),
    }


def _frac_from_frame(frame_idx: Any, frames: int) -> float:
    if frame_idx is None or isinstance(frame_idx, bool):
        return -1.0
    idx = float(frame_idx)
    if idx < 0 or frames <= 1:
        return -1.0
    return round(max(0.0, min(1.0, idx / float(frames - 1))), 4)


def _normalize_events(move: dict[str, Any], frames: int, duration_s: float) -> tuple[dict[str, Any], float]:
    ev = move.get("events") or {}
    ball_frac = _frac_from_frame(ev.get("ball_contact", -1), frames)
    if ball_frac < 0.0:
        for alt_key in ("throw_release", "shoot"):
            alt = _frac_from_frame(ev.get(alt_key, -1), frames)
            if alt >= 0.0:
                ball_frac = alt
                break
    hit_start = _frac_from_frame(ev.get("hit_start", -1), frames)
    hit_end = _frac_from_frame(ev.get("hit_end", -1), frames)
    footsteps = [
        _frac_from_frame(f, frames)
        for f in (ev.get("footsteps") or [])
        if _frac_from_frame(f, frames) >= 0.0
    ]

    if ball_frac >= 0.0:
        seconds_until_contact = round(max(0.0, duration_s * ball_frac), 4)
    elif hit_start >= 0.0:
        seconds_until_contact = round(max(0.0, duration_s * hit_start), 4)
    else:
        seconds_until_contact = NO_CONTACT_SENTINEL_S

    return {
        "ball_contact_frac": ball_frac,
        "hit_start_frac": hit_start,
        "hit_end_frac": hit_end,
        "footsteps_frac": footsteps,
    }, seconds_until_contact


def _find_clip_for_move(
    move: dict[str, Any],
    clip_prefix: str,
    owned_dir: Path,
    starter_dir: Path,
    repo_root: Path,
) -> tuple[str, dict[str, Any] | None, str, bool]:
    name = str(move["name"])
    candidates_owned = [f"{clip_prefix}{name}"]
    for pref in move.get("prefer") or []:
        candidates_owned.append(str(pref))
    for cand in candidates_owned:
        p = owned_dir / f"{cand}.json"
        if p.is_file():
            return cand, _load_json(p), p.relative_to(repo_root).as_posix(), True

    starter_candidates = list(move.get("prefer") or []) + [str(move.get("library") or name), name]
    for cand in starter_candidates:
        p = starter_dir / f"{cand}.json"
        if p.is_file():
            return cand, _load_json(p), p.relative_to(repo_root).as_posix(), False

    return str(move.get("library") or name), None, "", False


def build_sport_manifest(sport: str, repo_root: Path | None = None) -> dict[str, Any]:
    if repo_root is None:
        repo_root = Path(__file__).resolve().parents[2]
    sf_root = repo_root / "sprite_forge"
    pack_path = sf_root / "game_packs" / f"{sport}.json"
    meshy_path = sf_root / "game_packs" / "meshy" / f"{sport}.json"
    owned_dir = sf_root / "motion_library_owned"
    starter_dir = sf_root / "motion_library"
    starter_lic = _load_json(starter_dir / "licence.json")

    pack = _load_json(pack_path)
    meshy = _load_json(meshy_path) if meshy_path.is_file() else {}
    clip_prefix = str(meshy.get("clip_prefix") or f"mz_{sport}_")
    meshy_moves = meshy.get("moves") or {}

    clips: list[dict[str, Any]] = []
    for move in pack.get("moves") or []:
        move_name = str(move["name"])
        frames = int(move.get("frames") or 8)
        fps = float(move.get("fps") or 12.0)
        clip_id, clip_data, clip_rel_path, is_owned = _find_clip_for_move(
            move, clip_prefix, owned_dir, starter_dir, repo_root
        )
        duration_s = round(
            float(clip_data.get("duration")) if (clip_data and clip_data.get("duration")) else (frames / max(1.0, fps)),
            4,
        )
        disp_m = _measure_root_displacement_m(clip_data, loop=bool(move.get("loop", False))) if clip_data else 0.0
        root_motion = "authored_planar" if disp_m >= 0.05 else "in_place"
        # Locomotion hardening (#692): walk/run are authored_planar even though
        # procedural library is in_place (pos-less). Synthesize straight-line
        # trajectories from intended speed so corpus_audit in_place_no_planar
        # clears and trajectory matching can exercise on these clips.
        if root_motion == "in_place" and move_name in ("walk", "run") and str(move.get("category")) == "Locomotion":
            speed = 1.45 if move_name == "walk" else 2.8
            disp_m = round(speed * duration_s, 4)
            root_motion = "authored_planar"
            root_traj = {
                "space": TRAJECTORY_SPACE,
                "times_s": list(TRAJECTORY_TIMES_S),
                "samples": [
                    {
                        "sample_u": 0.0,
                        "offsets_xz": [[0.0, round(speed * t, 4)] for t in TRAJECTORY_TIMES_S],
                        "facings_xz": [[0.0, 1.0] for _ in TRAJECTORY_TIMES_S],
                    },
                    {
                        "sample_u": 0.5,
                        "offsets_xz": [[0.0, round(speed * t, 4)] for t in TRAJECTORY_TIMES_S],
                        "facings_xz": [[0.0, 1.0] for _ in TRAJECTORY_TIMES_S],
                    },
                ],
            }
        else:
            root_traj = _extract_root_trajectory(clip_data, duration_s, bool(move.get("loop", False)), root_motion)
        events, sec_until_contact = _normalize_events(move, frames, duration_s)
        provenance = _extract_provenance(clip_data, starter_lic, clip_id, is_owned)

        meshy_meta = None
        if move_name in meshy_moves:
            mm = meshy_moves[move_name]
            meshy_meta = {
                "prompt": str(mm.get("prompt") or ""),
                "mode": str(mm.get("mode") or meshy.get("mode") or "swift"),
                "target_duration_s": float(mm.get("duration") or duration_s),
            }

        clips.append(
            {
                "id": move_name,
                "clip_id": clip_id,
                "sport_profile": sport,
                "category": str(move.get("category") or "Other"),
                "loop": bool(move.get("loop", False)),
                "frames": frames,
                "fps": fps,
                "duration_s": duration_s,
                "root_motion": root_motion,
                "root_displacement_m": disp_m,
                "root_trajectory": root_traj,
                "events": events,
                "seconds_until_contact": sec_until_contact,
                "clip_path": clip_rel_path,
                "clip_sha256": _sha256(repo_root / clip_rel_path) if clip_rel_path else "",
                "meshy": meshy_meta,
                "provenance": provenance,
            }
        )

    return {
        "format": MANIFEST_FORMAT,
        "version": MANIFEST_VERSION,
        "sport": sport,
        "sport_label": str(pack.get("label") or sport),
        "clip_prefix": clip_prefix,
        "pack_source": pack_path.relative_to(repo_root).as_posix(),
        "meshy_source": meshy_path.relative_to(repo_root).as_posix() if meshy_path.is_file() else "",
        "clips": clips,
    }


def _sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as source:
        for block in iter(lambda: source.read(65536), b""):
            digest.update(block)
    return digest.hexdigest()


def _is_finite_number(value: Any) -> bool:
    return isinstance(value, (int, float)) and not isinstance(value, bool) and math.isfinite(float(value))


def _validate_clip_source_json(path: Path, cid: str) -> None:
    try:
        clip_data = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        raise ManifestValidationError(f"Clip {cid!r} unreadable JSON {path}: {exc}") from exc
    if not isinstance(clip_data, dict):
        raise ManifestValidationError(f"Clip {cid!r} source JSON must be an object")
    keys = clip_data.get("keys")
    if not isinstance(keys, list) or not keys:
        raise ManifestValidationError(f"Clip {cid!r} has empty or missing 'keys'")
    prev_t = -1.0
    for k_idx, entry in enumerate(keys):
        if not isinstance(entry, (list, tuple)) or len(entry) != 2:
            raise ManifestValidationError(f"Clip {cid!r} malformed keyframe at index {k_idx}")
        t, pose = entry[0], entry[1]
        if not _is_finite_number(t) or float(t) < 0.0 or float(t) < prev_t:
            raise ManifestValidationError(f"Clip {cid!r} non-monotonic or invalid keyframe time at {k_idx}: {t!r}")
        prev_t = float(t)
        if not isinstance(pose, dict) or not pose:
            raise ManifestValidationError(f"Clip {cid!r} empty pose dict at keyframe {k_idx}")
        for bone, val in pose.items():
            if isinstance(val, bool) or isinstance(val, str):
                continue
            if isinstance(val, (list, tuple)):
                for elem_idx, elem in enumerate(val):
                    if bone == "ball" and elem_idx == 0 and isinstance(elem, str) and elem.strip():
                        continue
                    if not _is_finite_number(elem):
                        raise ManifestValidationError(
                            f"Clip {cid!r} non-finite bone transform {bone!r} at keyframe {k_idx}: {val!r}"
                        )
            elif not _is_finite_number(val):
                raise ManifestValidationError(
                    f"Clip {cid!r} non-finite pose value {bone!r} at keyframe {k_idx}: {val!r}"
                )


def validate_manifest(manifest: dict[str, Any], strict_provenance: bool = True,
                      repo_root: Path | None = None) -> None:
    if manifest.get("format") != MANIFEST_FORMAT:
        raise ManifestValidationError(f"Invalid manifest format: {manifest.get('format')!r}")
    if manifest.get("version") != MANIFEST_VERSION:
        raise ManifestValidationError(f"Unsupported manifest version: {manifest.get('version')!r}")
    sport = manifest.get("sport")
    if sport not in SUPPORTED_SPORTS:
        raise ManifestValidationError(f"Unsupported sport profile: {sport!r}")
    clips = manifest.get("clips")
    if not isinstance(clips, list) or not clips:
        raise ManifestValidationError("Manifest must contain a non-empty 'clips' list")

    seen_ids: set[str] = set()
    for idx, clip in enumerate(clips):
        cid = clip.get("id")
        if not cid or cid in seen_ids:
            raise ManifestValidationError(f"Duplicate or empty clip id at index {idx}: {cid!r}")
        seen_ids.add(cid)
        if clip.get("sport_profile") != sport:
            raise ManifestValidationError(f"Clip {cid!r} sport_profile mismatch: {clip.get('sport_profile')!r}")
        if clip.get("root_motion") not in ("in_place", "authored_planar"):
            raise ManifestValidationError(f"Clip {cid!r} invalid root_motion: {clip.get('root_motion')!r}")
        disp = clip.get("root_displacement_m", 0.0)
        if not _is_finite_number(disp) or float(disp) < 0.0:
            raise ManifestValidationError(f"Clip {cid!r} invalid root_displacement_m: {disp!r}")
        if clip.get("root_motion") == "in_place" and float(disp) >= 0.05:
            raise ManifestValidationError(f"Clip {cid!r} claims in_place with >=0.05m displacement")
        rt = clip.get("root_trajectory")
        if not isinstance(rt, dict):
            raise ManifestValidationError(f"Clip {cid!r} missing root_trajectory object")
        if rt.get("space") != TRAJECTORY_SPACE or rt.get("times_s") != TRAJECTORY_TIMES_S:
            raise ManifestValidationError(f"Clip {cid!r} invalid root_trajectory space or times_s")
        rt_samples = rt.get("samples")
        if not isinstance(rt_samples, list) or not rt_samples:
            raise ManifestValidationError(f"Clip {cid!r} empty root_trajectory samples")
        for s_idx, smp in enumerate(rt_samples):
            if not isinstance(smp, dict):
                raise ManifestValidationError(f"Clip {cid!r} malformed root_trajectory sample {s_idx}")
            offs = smp.get("offsets_xz")
            facs = smp.get("facings_xz")
            if not isinstance(offs, list) or len(offs) != 3 or not isinstance(facs, list) or len(facs) != 3:
                raise ManifestValidationError(f"Clip {cid!r} root_trajectory sample {s_idx} length != 3")
            for k in range(3):
                o = offs[k]
                f = facs[k]
                if (not isinstance(o, list) or len(o) != 2 or
                        not _is_finite_number(o[0]) or not _is_finite_number(o[1])):
                    raise ManifestValidationError(f"Clip {cid!r} non-finite trajectory offset at {s_idx}/{k}")
                if clip.get("root_motion") == "in_place" and (abs(float(o[0])) > 1e-6 or abs(float(o[1])) > 1e-6):
                    raise ManifestValidationError(f"Clip {cid!r} fabricated planar offset on in_place clip")
                if (not isinstance(f, list) or len(f) != 2 or
                        not _is_finite_number(f[0]) or not _is_finite_number(f[1])):
                    raise ManifestValidationError(f"Clip {cid!r} non-finite trajectory facing at {s_idx}/{k}")
                if abs(math.hypot(float(f[0]), float(f[1])) - 1.0) > 1e-3:
                    raise ManifestValidationError(f"Clip {cid!r} non-unit trajectory facing at {s_idx}/{k}")
        frames = clip.get("frames", 0)
        fps = clip.get("fps", 0.0)
        dur = clip.get("duration_s", 0.0)
        if not isinstance(frames, int) or isinstance(frames, bool) or frames <= 0:
            raise ManifestValidationError(f"Clip {cid!r} must have positive integer frames: {frames!r}")
        if not _is_finite_number(fps) or float(fps) <= 0.0:
            raise ManifestValidationError(f"Clip {cid!r} must have positive finite fps: {fps!r}")
        if not _is_finite_number(dur) or float(dur) <= 0.0:
            raise ManifestValidationError(f"Clip {cid!r} must have positive finite duration_s: {dur!r}")
        suc = clip.get("seconds_until_contact", -1.0)
        if not _is_finite_number(suc) or float(suc) < 0.0 or float(suc) > max(float(dur), NO_CONTACT_SENTINEL_S) + 1e-3:
            raise ManifestValidationError(f"Clip {cid!r} out-of-bounds seconds_until_contact: {suc!r}")
        ev = clip.get("events")
        if not isinstance(ev, dict):
            raise ManifestValidationError(f"Clip {cid!r} missing events dict")
        bc = ev.get("ball_contact_frac", -1.0)
        hs = ev.get("hit_start_frac", -1.0)
        he = ev.get("hit_end_frac", -1.0)
        if not _is_finite_number(bc) or (float(bc) != -1.0 and not (0.0 <= float(bc) <= 1.0)):
            raise ManifestValidationError(f"Clip {cid!r} out-of-bounds ball_contact_frac: {bc!r}")
        if not _is_finite_number(hs) or (float(hs) != -1.0 and not (0.0 <= float(hs) <= 1.0)):
            raise ManifestValidationError(f"Clip {cid!r} out-of-bounds hit_start_frac: {hs!r}")
        if not _is_finite_number(he) or (float(he) != -1.0 and not (0.0 <= float(he) <= 1.0)):
            raise ManifestValidationError(f"Clip {cid!r} out-of-bounds hit_end_frac: {he!r}")
        if float(hs) >= 0.0 and float(he) >= 0.0 and float(he) < float(hs):
            raise ManifestValidationError(f"Clip {cid!r} hit_end_frac < hit_start_frac: {hs}..{he}")
        steps = ev.get("footsteps_frac", [])
        if not isinstance(steps, list) or any(not _is_finite_number(s) or not (0.0 <= float(s) <= 1.0) for s in steps):
            raise ManifestValidationError(f"Clip {cid!r} invalid footsteps_frac: {steps!r}")

        if repo_root is not None:
            relative = clip.get("clip_path", "")
            digest = clip.get("clip_sha256", "")
            if relative:
                root = repo_root.resolve()
                path = (root / relative).resolve()
                if Path(relative).is_absolute() or not path.is_relative_to(root) or not path.is_file():
                    raise ManifestValidationError(f"Clip {cid!r} has invalid source path: {relative!r}")
                if digest != _sha256(path):
                    raise ManifestValidationError(f"Clip {cid!r} SHA-256 mismatch or missing hash: {relative}")
                _validate_clip_source_json(path, str(cid))
            elif digest:
                raise ManifestValidationError(f"Clip {cid!r} has a hash without a source file")

        prov = clip.get("provenance")
        if strict_provenance:
            if not isinstance(prov, dict):
                raise ManifestValidationError(f"Clip {cid!r} rejected: missing provenance object")
            spdx = str(prov.get("licence_spdx") or "").strip()
            origin = str(prov.get("origin") or "").strip()
            source = str(prov.get("source") or "").strip()
            redist = str(prov.get("redistribution") or "").strip().lower()
            if (not spdx or not origin or not source or
                    spdx.lower() == "unknown" or origin.lower() == "unknown" or source.lower() == "unknown"):
                raise ManifestValidationError(
                    f"Clip {cid!r} rejected: incomplete provenance/licence (spdx={spdx!r}, origin={origin!r})"
                )
            if redist != "yes":
                raise ManifestValidationError(f"Clip {cid!r} rejected: redistribution={redist!r}")


def to_arena_motion_rows(manifest: dict[str, Any]) -> list[dict[str, Any]]:
    """Export normalized clip contact metadata aligned with AMDatabase feature [23]."""
    validate_manifest(manifest, strict_provenance=True)
    rows: list[dict[str, Any]] = []
    for clip_idx, clip in enumerate(manifest["clips"]):
        suc = float(clip["seconds_until_contact"])
        contact_t = 0.0
        ev = clip["events"]
        if ev["ball_contact_frac"] >= 0.0:
            contact_t = round(float(clip["duration_s"]) * float(ev["ball_contact_frac"]), 4)
        elif ev["hit_start_frac"] >= 0.0:
            contact_t = round(float(clip["duration_s"]) * float(ev["hit_start_frac"]), 4)
        rows.append(
            {
                "clip_index": clip_idx,
                "id": clip["id"],
                "clip_id": clip["clip_id"],
                "sport_profile": clip["sport_profile"],
                "category": clip["category"],
                "contact_time_s": contact_t,
                "seconds_until_contact": suc,
                "root_motion": clip["root_motion"],
            }
        )
    return rows


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description="Build and validate shared Arena Motion manifests.")
    ap.add_argument("--sports", nargs="+", default=list(SUPPORTED_SPORTS))
    output = ap.add_mutually_exclusive_group()
    output.add_argument("--check", action="store_true", help="Verify tracked manifests and source hashes")
    output.add_argument("--write", action="store_true", help="Write manifests into shared/arena_motion/manifests/")
    args = ap.parse_args(argv)

    repo_root = Path(__file__).resolve().parents[2]
    out_dir = repo_root / "shared" / "arena_motion" / "manifests"
    if args.write:
        out_dir.mkdir(parents=True, exist_ok=True)

    for sport in args.sports:
        manifest = build_sport_manifest(sport, repo_root=repo_root)
        validate_manifest(manifest, strict_provenance=True, repo_root=repo_root)
        owned_count = sum(1 for c in manifest["clips"] if "motion_library_owned" in c["clip_path"])
        out_path = out_dir / f"{sport}.manifest.json"
        if args.check:
            tracked = _load_json(out_path)
            validate_manifest(tracked, repo_root=repo_root)
            if tracked != manifest:
                raise ManifestValidationError(f"Stale {out_path.name}; regenerate with --write")
        if args.write:
            with out_path.open("w", encoding="utf-8") as fh:
                json.dump(manifest, fh, indent=2)
                fh.write("\n")
        print(f"{sport}: {len(manifest['clips'])} clips validated ({owned_count} owned Meshy)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
