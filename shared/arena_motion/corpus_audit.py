#!/usr/bin/env python3
"""Comprehensive corpus quality and provenance gates for Arena Motion."""
from __future__ import annotations

import argparse
import json
import math
import os
import struct
import subprocess
import sys
from pathlib import Path
from typing import Any

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

import budget_audit as B  # noqa: E402
import manifest as M  # noqa: E402
import rig_audit as R  # noqa: E402
import runtime_inventory as I  # noqa: E402

IN_PLACE_LOCOMOTION_CLIPS = ("idle", "jog", "run", "sidestep", "run_ball", "keeper_idle")
COMPONENT_COUNT = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}
COMPONENT_UNPACK = {5120: "b", 5121: "B", 5122: "h", 5123: "H", 5125: "I", 5126: "f"}


class CorpusAuditError(ValueError):
    """Raised when a runtime motion corpus fails quality or provenance gates."""


def _is_finite(val: Any) -> bool:
    return isinstance(val, (int, float)) and not isinstance(val, bool) and math.isfinite(float(val))


def _load_glb_with_bin(path: Path) -> tuple[dict[str, Any], bytes]:
    raw = path.read_bytes()
    if len(raw) < 20 or raw[:4] != b"glTF":
        raise CorpusAuditError(f"{path}: invalid GLB header")
    off = 12
    gltf: dict[str, Any] | None = None
    bin_chunk = b""
    while off + 8 <= len(raw):
        clen, ctype = struct.unpack_from("<II", raw, off)
        off += 8
        payload = raw[off:off + clen]
        off += clen
        if ctype == 0x4E4F534A:
            gltf = json.loads(payload.decode("utf-8"))
        elif ctype == 0x004E4942:
            bin_chunk = payload
    if gltf is None:
        raise CorpusAuditError(f"{path}: missing JSON chunk")
    return gltf, bin_chunk


def _read_accessor(gltf: dict[str, Any], bin_chunk: bytes, accessor_idx: int) -> list[tuple[float, ...]]:
    accessors = gltf.get("accessors", [])
    views = gltf.get("bufferViews", [])
    if not (0 <= accessor_idx < len(accessors)):
        raise CorpusAuditError(f"Invalid accessor index {accessor_idx}")
    acc = accessors[accessor_idx]
    bv = views[acc["bufferView"]]
    count = int(acc["count"])
    if count <= 0:
        raise CorpusAuditError(f"Empty accessor {accessor_idx}")
    comp_type = int(acc["componentType"])
    if comp_type not in COMPONENT_UNPACK:
        raise CorpusAuditError(f"Unsupported accessor componentType {comp_type}")
    k = COMPONENT_COUNT[acc["type"]]
    fmt_char = COMPONENT_UNPACK[comp_type]
    elem_size = struct.calcsize(f"<{fmt_char}") * k
    stride = int(bv.get("byteStride") or elem_size)
    base = int(bv.get("byteOffset", 0)) + int(acc.get("byteOffset", 0))
    if base + (count - 1) * stride + elem_size > len(bin_chunk):
        raise CorpusAuditError(f"Accessor {accessor_idx} exceeds binary buffer bounds")
    fmt = f"<{k}{fmt_char}"
    out: list[tuple[float, ...]] = []
    for i in range(count):
        vals = struct.unpack_from(fmt, bin_chunk, base + i * stride)
        out.append(tuple(float(v) for v in vals))
    return out


def audit_glb_animations(
    path: Path,
    bindings: tuple[Any, ...] = R.LEGS,
    verify_rig: bool = True,
    root_bone: str = "pelvis",
    expected_joints: int = 52,
) -> dict[str, Any]:
    """Validate GLB rig, animation keyframe finiteness, contact/timing sanity, and in-place locomotion."""
    gltf, bin_chunk = _load_glb_with_bin(path)
    if verify_rig:
        R.verify_rig(gltf, bindings, expected_count=expected_joints)
    else:
        skins = gltf.get("skins") or []
        if not skins or len(skins[0].get("joints") or []) != expected_joints:
            raise CorpusAuditError(f"{path}: expected {expected_joints} joints")
    nodes = gltf.get("nodes", [])
    pelvis_idx = next((i for i, n in enumerate(nodes) if n.get("name") == root_bone), -1)
    if pelvis_idx < 0:
        raise CorpusAuditError(f"{path}: missing {root_bone!r} node")

    animations = gltf.get("animations")
    if not isinstance(animations, list) or not animations:
        raise CorpusAuditError(f"{path}: empty or missing animations list")

    pelvis_planar_disp: dict[str, float] = {}
    for idx, anim in enumerate(animations):
        name = str(anim.get("name") or "").strip()
        if not name:
            raise CorpusAuditError(f"{path}: animation index {idx} has empty name")
        channels = anim.get("channels")
        samplers = anim.get("samplers")
        if not isinstance(channels, list) or not channels or not isinstance(samplers, list) or not samplers:
            raise CorpusAuditError(f"{path}: animation {name!r} has empty channels or samplers")

        for s_idx, sampler in enumerate(samplers):
            times = _read_accessor(gltf, bin_chunk, int(sampler["input"]))
            prev_t = -1.0
            for t_tuple in times:
                t = t_tuple[0]
                if not math.isfinite(t) or t < 0.0 or t < prev_t:
                    raise CorpusAuditError(f"{path}: animation {name!r} sampler {s_idx} invalid time {t}")
                prev_t = t

        for ch in channels:
            s_idx = int(ch["sampler"])
            if not (0 <= s_idx < len(samplers)):
                raise CorpusAuditError(f"{path}: animation {name!r} invalid sampler {s_idx}")
            target = ch.get("target", {})
            tpath = target.get("path")
            outputs = _read_accessor(gltf, bin_chunk, int(samplers[s_idx]["output"]))
            for vec in outputs:
                if any(not math.isfinite(v) for v in vec):
                    raise CorpusAuditError(
                        f"{path}: animation {name!r} non-finite {tpath} transform value {vec}"
                    )
                if tpath == "rotation" and len(vec) == 4:
                    norm = math.sqrt(sum(v * v for v in vec))
                    if not math.isfinite(norm) or norm < 1e-6:
                        raise CorpusAuditError(
                            f"{path}: animation {name!r} degenerate rotation quaternion {vec}"
                        )
            if target.get("node") == pelvis_idx and tpath == "translation" and len(outputs) >= 2:
                dx = outputs[-1][0] - outputs[0][0]
                dz = outputs[-1][2] - outputs[0][2]
                pelvis_planar_disp[name] = math.hypot(dx, dz)

    for clip_name in IN_PLACE_LOCOMOTION_CLIPS:
        if clip_name in pelvis_planar_disp and pelvis_planar_disp[clip_name] >= 0.05:
            raise CorpusAuditError(
                f"{path}: in-place locomotion clip {clip_name!r} fabricated planar displacement "
                f"{pelvis_planar_disp[clip_name]:.4f}m >= 0.05m"
            )

    return {"clips": len(animations), "in_place_checked": sum(1 for c in IN_PLACE_LOCOMOTION_CLIPS if any(a.get("name") == c for a in animations))}


def audit_afl_corpus(assets_dir: Path) -> dict[str, Any]:
    """Validate afl_motion.json, afl_motion_features.json, and afl_owned_motion_sources.json."""
    motion_path = assets_dir / "afl_motion.json"
    feat_path = assets_dir / "afl_motion_features.json"
    owned_path = assets_dir / "afl_owned_motion_sources.json"
    motion = json.loads(motion_path.read_text(encoding="utf-8"))
    feat = json.loads(feat_path.read_text(encoding="utf-8"))
    owned = json.loads(owned_path.read_text(encoding="utf-8"))

    clips = motion.get("clips")
    if not isinstance(clips, list) or not clips:
        raise CorpusAuditError("afl_motion.json has empty or missing clips")
    clip_ids: set[str] = set()
    for c in clips:
        cid = str(c.get("id") or "").strip()
        if not cid or cid in clip_ids:
            raise CorpusAuditError(f"afl_motion.json duplicate or empty clip id {cid!r}")
        clip_ids.add(cid)
        dur = c.get("duration")
        if not _is_finite(dur) or float(dur) <= 0.0:
            raise CorpusAuditError(f"afl_motion.json clip {cid!r} invalid duration {dur!r}")
        cf = c.get("contactFraction", -1)
        if not _is_finite(cf) or (float(cf) != -1.0 and not (0.0 <= float(cf) <= 1.0)):
            raise CorpusAuditError(f"afl_motion.json clip {cid!r} out-of-bounds contactFraction {cf!r}")
        if cid.startswith("mz_aussie_"):
            meta = owned.get(cid)
            src_val = str(meta.get("source") or "").strip() if isinstance(meta, dict) else ""
            if not isinstance(meta, dict) or not src_val or src_val.lower() == "unknown":
                raise CorpusAuditError(f"afl_owned_motion_sources.json missing or unknown owned clip {cid!r}")
            lic = meta.get("licence")
            spdx_val = str(lic.get("spdx") or "").strip() if isinstance(lic, dict) else ""
            if not isinstance(lic, dict) or not spdx_val or spdx_val.lower() == "unknown":
                raise CorpusAuditError(f"afl_owned_motion_sources.json clip {cid!r} missing or unknown licence.spdx")
            if str(lic.get("redistribution") or "").strip().lower() != "yes":
                raise CorpusAuditError(f"afl_owned_motion_sources.json clip {cid!r} redistribution != 'yes'")

    if feat.get("version") != 2 or feat.get("featureSchemaVersion") != 2 or feat.get("dimensions") != 24:
        raise CorpusAuditError("afl_motion_features.json invalid schema v2 header")
    if feat.get("trajectoryTimes") != [0.2, 0.4, 0.6] or feat.get("space") != "facing_root_xz":
        raise CorpusAuditError("afl_motion_features.json trajectoryTimes or space mismatch")
    norm = feat.get("normalization", {})
    mean = norm.get("mean", [])
    std = norm.get("stdDev", [])
    weights = feat.get("weights", [])
    if len(mean) != 24 or len(std) != 24 or len(weights) != 24:
        raise CorpusAuditError("afl_motion_features.json normalization/weights length != 24")
    if any(not _is_finite(x) for x in mean):
        raise CorpusAuditError("afl_motion_features.json non-finite normalization mean")
    if any(not _is_finite(x) or float(x) <= 0.0 for x in std):
        raise CorpusAuditError("afl_motion_features.json invalid normalization stdDev")
    if any(not _is_finite(x) or float(x) < 0.0 for x in weights):
        raise CorpusAuditError("afl_motion_features.json invalid weights")

    rows = feat.get("rows")
    if not isinstance(rows, list) or not rows:
        raise CorpusAuditError("afl_motion_features.json empty rows")
    seen_row_keys: set[tuple[Any, ...]] = set()
    for idx, r in enumerate(rows):
        rcid = r.get("clipId")
        if rcid not in clip_ids:
            raise CorpusAuditError(f"afl_motion_features.json row {idx} unknown clipId {rcid!r}")
        row_key = (rcid, r.get("frameIndex"), r.get("category"), r.get("ballState"), r.get("styleTag", ""))
        if row_key in seen_row_keys:
            raise CorpusAuditError(f"afl_motion_features.json duplicate row key under same filter set: {row_key!r}")
        seen_row_keys.add(row_key)
        phase = r.get("phase")
        if not _is_finite(phase) or not (0.0 <= float(phase) <= 1.0):
            raise CorpusAuditError(f"afl_motion_features.json row {idx} invalid phase {phase!r}")
        fvec = r.get("features")
        if not isinstance(fvec, list) or len(fvec) != 24 or any(not _is_finite(v) for v in fvec):
            raise CorpusAuditError(f"afl_motion_features.json row {idx} non-finite or wrong-length features")
        if not (0.0 <= float(fvec[23]) <= 1.5):
            raise CorpusAuditError(f"afl_motion_features.json row {idx} invalid time_to_contact {fvec[23]}")
        for d in (17, 19, 21):
            norm_dir = math.hypot(float(fvec[d]), float(fvec[d + 1]))
            if abs(norm_dir - 1.0) > 1e-3:
                raise CorpusAuditError(
                    f"afl_motion_features.json row {idx} non-unit trajectory direction at dim {d}: {norm_dir}"
                )
    return {"clips": len(clips), "feature_rows": len(rows)}


def audit_gaelic_meshy_metadata(path: Path) -> int:
    data = json.loads(path.read_text(encoding="utf-8"))
    if not str(data.get("licence") or "").strip() or not str(data.get("owner") or "").strip():
        raise CorpusAuditError(f"{path}: missing licence or owner")
    clips = data.get("clips")
    if not isinstance(clips, dict) or not clips:
        raise CorpusAuditError(f"{path}: empty clips dictionary")
    for name, entry in clips.items():
        if not str(entry.get("source") or "").strip() or not str(entry.get("sha256") or "").strip():
            raise CorpusAuditError(f"{path}: clip {name!r} missing source or sha256")
        secs = entry.get("seconds")
        if not _is_finite(secs) or float(secs) <= 0.0:
            raise CorpusAuditError(f"{path}: clip {name!r} invalid seconds {secs!r}")
        cf = entry.get("contact_frac", -1.0)
        if not _is_finite(cf) or (float(cf) != -1.0 and not (0.0 <= float(cf) <= 1.0)):
            raise CorpusAuditError(f"{path}: clip {name!r} out-of-bounds contact_frac {cf!r}")
    return len(clips)


def audit_manifests(repo_root: Path) -> dict[str, Any]:
    summary: dict[str, Any] = {}
    for sport in M.SUPPORTED_SPORTS:
        path = repo_root / "shared" / "arena_motion" / "manifests" / f"{sport}.manifest.json"
        if not path.is_file():
            raise CorpusAuditError(f"Missing manifest: {path}")
        man = json.loads(path.read_text(encoding="utf-8"))
        M.validate_manifest(man, strict_provenance=True, repo_root=repo_root)
        rebuilt = M.build_sport_manifest(sport, repo_root=repo_root)
        if man != rebuilt:
            raise CorpusAuditError(f"Stale manifest {path.name}; regenerate with manifest.py --write")
        owned_count = 0
        for clip in man["clips"]:
            cid = str(clip.get("clip_id") or "")
            if cid.startswith("mz_"):
                owned_count += 1
                prov = clip.get("provenance") or {}
                if prov.get("licence_spdx") != "LicenseRef-Owned-Meshy":
                    raise CorpusAuditError(
                        f"{path.name}: owned clip {cid!r} has unexpected licence_spdx {prov.get('licence_spdx')!r}"
                    )
        traj_counts = audit_trajectory_contact(man, sport)
        summary[sport] = {
            "clips": len(man["clips"]),
            "owned_meshy": owned_count,
            "authored_planar": sum(1 for c in man["clips"] if c["root_motion"] == "authored_planar"),
            "trajectory_gated": traj_counts["clips"],
        }
    return summary


_ACTION_CONTACT_CATEGORIES = {"Ball handling", "Passing", "Kicking", "Goalkeeper"}
_HIT_WINDOW_CATEGORIES = {"Defence"}
_FOOTSTEP_CATEGORIES = {"Locomotion", "Evasion"}
# Continuous ball-carry has no release point — not a contact event (#692).
_CONTACT_EXEMPT_IDS = {"hold", "carry"}
# Stationary actions are intentionally in_place — no planar trajectory (#692).
_IN_PLACE_STATIONARY_EXEMPT = {"hold", "catch_aerial", "block", "jump", "injured_idle", "goalkeeper_save", "goalkeeper_throw_out", "solo", "hand_pass"}
# Manifest-layer metadata gaps that fail closed (#645): trajectory and contact
# metadata must be measured or explicitly exempted per clip. GLB bake-in
# coverage (missing_in_glb) and the runtime fallback tables stay report-only —
# they are the documented gradual-migration/fallback layers.
_MANIFEST_GAP_FAIL_KINDS = (
    "missing_contact_frac",
    "missing_hit_window",
    "missing_footsteps_frac",
    "in_place_no_planar_trajectory",
)
_REQUIRED_EVENT_KEYS = ("ball_contact_frac", "hit_start_frac", "hit_end_frac", "footsteps_frac")


def audit_trajectory_contact(manifest: dict[str, Any], sport: str) -> dict[str, int]:
    """Structural and consistency gates for root trajectories and paired contact metadata (#645).

    Encodes the manifest generator's own semantics (manifest.py): trajectory
    space/times are pinned, in_place clips carry one strictly-zero sample,
    authored_planar clips carry measured-or-declared non-zero travel, and
    ``seconds_until_contact`` must pair exactly with ``events`` (1.5 sentinel
    when there is no contact). Fails closed on missing or inconsistent data;
    never fabricates or repairs values.
    """
    counts = {"clips": 0, "authored_planar": 0, "in_place": 0}
    for clip in manifest.get("clips") or []:
        cid = str(clip.get("id") or clip.get("clip_id") or "?")
        where = f"{sport}:{cid}"
        rm = str(clip.get("root_motion") or "")
        if rm not in ("authored_planar", "in_place"):
            raise CorpusAuditError(f"{where}: unknown root_motion {rm!r}")
        dur = clip.get("duration_s")
        if not _is_finite(dur) or float(dur) <= 0.0:
            raise CorpusAuditError(f"{where}: invalid duration_s {dur!r}")
        disp = clip.get("root_displacement_m")
        if not _is_finite(disp) or float(disp) < 0.0:
            raise CorpusAuditError(f"{where}: invalid root_displacement_m {disp!r}")
        traj = clip.get("root_trajectory") or {}
        if traj.get("space") != M.TRAJECTORY_SPACE:
            raise CorpusAuditError(f"{where}: root_trajectory.space must be {M.TRAJECTORY_SPACE!r}")
        if traj.get("times_s") != M.TRAJECTORY_TIMES_S:
            raise CorpusAuditError(f"{where}: root_trajectory.times_s must be {M.TRAJECTORY_TIMES_S!r}")
        samples = traj.get("samples") or []
        if not samples:
            raise CorpusAuditError(f"{where}: root_trajectory.samples missing or empty")
        prev_u = -1.0
        nonzero = False
        for s_i, s in enumerate(samples):
            u = s.get("sample_u")
            if not _is_finite(u) or not (0.0 <= float(u) <= 1.0) or float(u) <= prev_u:
                raise CorpusAuditError(f"{where}: sample {s_i} sample_u {u!r} not strictly ascending in [0, 1]")
            prev_u = float(u)
            offs = s.get("offsets_xz")
            facs = s.get("facings_xz")
            if not isinstance(offs, list) or len(offs) != 3:
                raise CorpusAuditError(f"{where}: sample {s_i} offsets_xz must hold 3 [x, z] pairs")
            if not isinstance(facs, list) or len(facs) != 3:
                raise CorpusAuditError(f"{where}: sample {s_i} facings_xz must hold 3 [sin, cos] pairs")
            for j, off in enumerate(offs):
                if not (isinstance(off, (list, tuple)) and len(off) == 2 and all(_is_finite(v) for v in off)):
                    raise CorpusAuditError(f"{where}: sample {s_i} offsets_xz[{j}] invalid {off!r}")
                if float(off[0]) != 0.0 or float(off[1]) != 0.0:
                    nonzero = True
            for j, fac in enumerate(facs):
                if not (isinstance(fac, (list, tuple)) and len(fac) == 2 and all(_is_finite(v) for v in fac)):
                    raise CorpusAuditError(f"{where}: sample {s_i} facings_xz[{j}] invalid {fac!r}")
                norm2 = float(fac[0]) ** 2 + float(fac[1]) ** 2
                if abs(norm2 - 1.0) > 1e-3:
                    raise CorpusAuditError(f"{where}: sample {s_i} facings_xz[{j}] not a unit facing (norm^2={norm2:.6f})")
        if rm == "in_place":
            if len(samples) != 1 or nonzero:
                raise CorpusAuditError(f"{where}: in_place clips must carry exactly one strictly-zero trajectory sample")
            if float(disp) >= 0.05:
                raise CorpusAuditError(f"{where}: in_place clip root_displacement_m {disp!r} must stay below the 0.05 m threshold")
        else:
            if not nonzero:
                raise CorpusAuditError(f"{where}: authored_planar clip has an all-zero root_trajectory")
            if float(disp) < 0.05:
                raise CorpusAuditError(f"{where}: authored_planar clip root_displacement_m {disp!r} below the 0.05 m threshold")
        ev = clip.get("events")
        if not isinstance(ev, dict):
            raise CorpusAuditError(f"{where}: events missing")
        for k in _REQUIRED_EVENT_KEYS:
            if k not in ev:
                raise CorpusAuditError(f"{where}: events.{k} missing")
        fracs: dict[str, float] = {}
        for k in ("ball_contact_frac", "hit_start_frac", "hit_end_frac"):
            v = ev.get(k)
            if not _is_finite(v) or not (-1.0 <= float(v) <= 1.0):
                raise CorpusAuditError(f"{where}: events.{k} out of [-1, 1]: {v!r}")
            fracs[k] = float(v)
        steps = ev.get("footsteps_frac")
        if not isinstance(steps, list):
            raise CorpusAuditError(f"{where}: events.footsteps_frac must be a list")
        for v in steps:
            if not _is_finite(v) or not (0.0 <= float(v) <= 1.0):
                raise CorpusAuditError(f"{where}: events.footsteps_frac entry out of [0, 1]: {v!r}")
        if fracs["hit_start_frac"] >= 0.0 and fracs["hit_end_frac"] >= 0.0 and fracs["hit_start_frac"] > fracs["hit_end_frac"]:
            raise CorpusAuditError(
                f"{where}: hit window reversed (hit_start_frac {fracs['hit_start_frac']} > hit_end_frac {fracs['hit_end_frac']})"
            )
        if fracs["ball_contact_frac"] >= 0.0:
            expected = round(max(0.0, float(dur) * fracs["ball_contact_frac"]), 4)
        elif fracs["hit_start_frac"] >= 0.0:
            expected = round(max(0.0, float(dur) * fracs["hit_start_frac"]), 4)
        else:
            expected = M.NO_CONTACT_SENTINEL_S
        got = clip.get("seconds_until_contact")
        if not _is_finite(got) or abs(float(got) - expected) > 1e-6:
            raise CorpusAuditError(
                f"{where}: seconds_until_contact {got!r} inconsistent with events (expected {expected!r})"
            )
        counts["clips"] += 1
        counts[rm] += 1
    return counts


def fail_on_manifest_metadata_gaps(coverage: dict[str, Any]) -> None:
    """Fail closed on manifest-layer trajectory/contact gaps (#645).

    ``missing_in_glb`` (gradual GLB bake-in) and the runtime fallback tables
    (afl_motion.json / meshy_clips.json) are report-only layers and do not
    fail here.
    """
    for sport, s in coverage["manifests"].items():
        for kind in _MANIFEST_GAP_FAIL_KINDS:
            n = int(s["missing_counts"].get(kind, 0))
            if n:
                raise CorpusAuditError(
                    f"{sport}: {n} clip(s) with {kind} — measure the metadata or add an explicit per-clip exemption"
                )


def _glb_animation_names(path: Path) -> set[str]:
    gltf, _ = _load_glb_with_bin(path)
    return {str(a.get("name") or "") for a in (gltf.get("animations") or [])}


def build_coverage_report(repo_root: Path) -> dict[str, Any]:
    """Report per-clip root trajectory, contact, and foot-plant metadata across all sports, explicitly listing missing items."""
    gaelic_anims = _glb_animation_names(repo_root / "Gaelic_Football_3d" / "assets" / "models" / "gaelic_player.glb")
    afl_anims = _glb_animation_names(repo_root / "aussies_rules_3d" / "public" / "assets" / "gaelic_player.glb")
    hurling_anims = _glb_animation_names(repo_root / "Hurling_3d" / "assets" / "hurler_squad.glb")
    meshy_clips = json.loads(
        (repo_root / "Gaelic_Football_3d" / "assets" / "models" / "meshy_clips.json").read_text(encoding="utf-8")
    ).get("clips", {})
    afl_motion = json.loads(
        (repo_root / "aussies_rules_3d" / "public" / "assets" / "afl_motion.json").read_text(encoding="utf-8")
    ).get("clips", [])
    afl_by_id = {str(c["id"]): c for c in afl_motion}
    afl_feat_rows = json.loads(
        (repo_root / "aussies_rules_3d" / "public" / "assets" / "afl_motion_features.json").read_text(encoding="utf-8")
    ).get("rows", [])
    afl_rows_by_clip: dict[str, int] = {}
    for r in afl_feat_rows:
        cid = str(r.get("clipId") or "")
        afl_rows_by_clip[cid] = afl_rows_by_clip.get(cid, 0) + 1

    sports_out: dict[str, Any] = {}
    sport_glbs = {
        "gaelic": gaelic_anims,
        "aussie_rules": afl_anims,
        "hurling": hurling_anims,
    }
    for sport in ("gaelic", "aussie_rules", "hurling"):
        man_path = repo_root / "shared" / "arena_motion" / "manifests" / f"{sport}.manifest.json"
        man = json.loads(man_path.read_text(encoding="utf-8"))
        glb_set = sport_glbs[sport]
        clip_rows: list[dict[str, Any]] = []
        missing_totals: dict[str, int] = {}
        for c in man["clips"]:
            cid = str(c["id"])
            clip_id = str(c["clip_id"])
            cat = str(c["category"])
            ev = c.get("events") or {}
            traj = c.get("root_trajectory") or {}
            traj_samples = len(traj.get("samples") or [])
            ball_contact = float(ev.get("ball_contact_frac", -1.0))
            hit_start = float(ev.get("hit_start_frac", -1.0))
            hit_end = float(ev.get("hit_end_frac", -1.0))
            footsteps = list(ev.get("footsteps_frac") or [])
            short_mz = clip_id.replace("mz_gaelic_", "mz_").replace("mz_aussie_", "mz_")
            in_glb = (clip_id in glb_set) or (short_mz in glb_set) or (cid in glb_set)
            missing: list[str] = []
            if not in_glb:
                missing.append("missing_in_glb")
            if c["root_motion"] != "authored_planar" and cid not in _IN_PLACE_STATIONARY_EXEMPT and cid != "idle":
                missing.append("in_place_no_planar_trajectory")
            if cat in _ACTION_CONTACT_CATEGORIES and cid not in _CONTACT_EXEMPT_IDS and ball_contact < 0.0:
                missing.append("missing_contact_frac")
            if cat in _HIT_WINDOW_CATEGORIES and (hit_start < 0.0 or hit_end < 0.0):
                missing.append("missing_hit_window")
            if cat in _FOOTSTEP_CATEGORIES and cid != "idle" and not footsteps:
                missing.append("missing_footsteps_frac")
            if sport == "gaelic" and short_mz in meshy_clips:
                mc_contact = float(meshy_clips[short_mz].get("contact_frac", -1.0))
                if cat in _ACTION_CONTACT_CATEGORIES and cid not in _CONTACT_EXEMPT_IDS and mc_contact < 0.0:
                    missing.append("meshy_clips_contact_unmeasured")
            for m_item in missing:
                missing_totals[m_item] = missing_totals.get(m_item, 0) + 1
            clip_rows.append({
                "id": cid,
                "clip_id": clip_id,
                "category": cat,
                "in_glb": in_glb,
                "root_motion": c["root_motion"],
                "root_displacement_m": c["root_displacement_m"],
                "trajectory_samples": traj_samples,
                "contact_frac": ball_contact,
                "hit_window": [hit_start, hit_end],
                "footsteps_frac": footsteps,
                "missing": missing,
            })
        sports_out[sport] = {
            "total_clips": len(clip_rows),
            "in_glb": sum(1 for r in clip_rows if r["in_glb"]),
            "authored_planar": sum(1 for r in clip_rows if r["root_motion"] == "authored_planar"),
            "with_contact_frac": sum(1 for r in clip_rows if r["contact_frac"] >= 0.0),
            "with_footsteps": sum(1 for r in clip_rows if r["footsteps_frac"]),
            "missing_counts": missing_totals,
            "clips": clip_rows,
        }

    # Include runtime-specific clip tables (AFL afl_motion.json + Gaelic meshy_clips.json)
    afl_runtime_rows: list[dict[str, Any]] = []
    afl_missing_counts: dict[str, int] = {}
    for cid in sorted(afl_by_id):
        c = afl_by_id[cid]
        missing: list[str] = []
        if cid not in afl_anims:
            missing.append("missing_in_glb")
        if c.get("category") in ("Kick", "Pass", "Approach", "KeeperDive", "Skill") and float(c.get("contactFraction", -1.0)) < 0.0:
            missing.append("runtime_contact_unverified")
        if c.get("category") in ("Locomotion", "Cut") and not (c.get("footPlantFrames") or []):
            missing.append("runtime_foot_plants_empty")
        for m_item in missing:
            afl_missing_counts[m_item] = afl_missing_counts.get(m_item, 0) + 1
        afl_runtime_rows.append({
            "id": cid,
            "category": c["category"],
            "in_glb": cid in afl_anims,
            "feature_rows": afl_rows_by_clip.get(cid, 0),
            "contactFraction": c.get("contactFraction", -1),
            "footPlantFrames": c.get("footPlantFrames", []),
            "missing": missing,
        })

    gaelic_meshy_rows: list[dict[str, Any]] = []
    gaelic_meshy_missing: dict[str, int] = {}
    for cid in sorted(meshy_clips):
        e = meshy_clips[cid]
        cf = float(e.get("contact_frac", -1.0))
        missing = ["no_contact_frac"] if cf < 0.0 else []
        for m_item in missing:
            gaelic_meshy_missing[m_item] = gaelic_meshy_missing.get(m_item, 0) + 1
        gaelic_meshy_rows.append({
            "id": cid,
            "in_glb": cid in gaelic_anims,
            "seconds": e.get("seconds"),
            "contact_frac": cf,
            "missing": missing,
        })

    return {
        "manifests": sports_out,
        "aussie_runtime_clips": {
            "total_clips": len(afl_runtime_rows),
            "with_contact": sum(1 for r in afl_runtime_rows if float(r["contactFraction"]) >= 0.0),
            "with_foot_plants": sum(1 for r in afl_runtime_rows if r["footPlantFrames"]),
            "missing_counts": afl_missing_counts,
            "clips": afl_runtime_rows,
        },
        "gaelic_meshy_clips": {
            "total_clips": len(gaelic_meshy_rows),
            "in_glb": sum(1 for r in gaelic_meshy_rows if r["in_glb"]),
            "with_contact": sum(1 for r in gaelic_meshy_rows if r["contact_frac"] >= 0.0),
            "missing_counts": gaelic_meshy_missing,
            "clips": gaelic_meshy_rows,
        },
    }


def audit_all(repo_root: Path) -> dict[str, Any]:
    manifests = audit_manifests(repo_root)
    inv_data = json.loads((HERE / "runtime_inventory.json").read_text(encoding="utf-8"))
    if inv_data.get("version") != 1:
        raise CorpusAuditError("Unsupported runtime inventory version")
    I.verify(repo_root, inv_data["assets"])
    gaelic_glb = audit_glb_animations(
        repo_root / "Gaelic_Football_3d" / "assets" / "models" / "gaelic_player.glb",
        bindings=R.RIGS["Gaelic_Football_3d/assets/models/gaelic_player.glb"],
    )
    hurling_glb = audit_glb_animations(
        repo_root / "Hurling_3d" / "assets" / "hurler_squad.glb",
        verify_rig=False,
        root_bone="hips",
        expected_joints=62,
    )
    afl_glb = audit_glb_animations(
        repo_root / "aussies_rules_3d" / "public" / "assets" / "gaelic_player.glb",
        bindings=R.RIGS["aussies_rules_3d/public/assets/gaelic_player.glb"],
    )
    afl = audit_afl_corpus(repo_root / "aussies_rules_3d" / "public" / "assets")
    meshy_count = audit_gaelic_meshy_metadata(repo_root / "Gaelic_Football_3d" / "assets" / "models" / "meshy_clips.json")
    budgets = B.verify_all(repo_root=repo_root)
    coverage = build_coverage_report(repo_root)
    fail_on_manifest_metadata_gaps(coverage)
    return {
        "manifests": manifests,
        "gaelic_glb": gaelic_glb,
        "hurling_glb": hurling_glb,
        "afl_glb": afl_glb,
        "afl_corpus": afl,
        "gaelic_meshy_clips": meshy_count,
        "budgets": budgets,
        "coverage_summary": {
            "gaelic_manifest_authored_planar": coverage["manifests"]["gaelic"]["authored_planar"],
            "aussie_manifest_authored_planar": coverage["manifests"]["aussie_rules"]["authored_planar"],
            "gaelic_meshy_with_contact": coverage["gaelic_meshy_clips"]["with_contact"],
            "aussie_runtime_with_contact": coverage["aussie_runtime_clips"]["with_contact"],
        },
    }


def _git_commit(repo_root: Path) -> str:
    """Exact head SHA for machine-readable gate reports (CI supplies GITHUB_SHA)."""
    env = (os.environ.get("GITHUB_SHA") or os.environ.get("GIT_COMMIT") or "").strip()
    if env:
        return env
    try:
        out = subprocess.run(
            ["git", "rev-parse", "HEAD"], cwd=repo_root, capture_output=True, text=True, timeout=10
        )
        if out.returncode == 0 and out.stdout.strip():
            return out.stdout.strip()
    except (OSError, subprocess.SubprocessError):
        pass
    return "unknown"


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description="Corpus quality, trajectory, contact, provenance, and LOD gates.")
    ap.add_argument("--json", action="store_true", help="Emit machine-readable JSON gate report")
    ap.add_argument("--coverage", action="store_true", help="Emit per-clip root-trajectory and contact coverage report")
    ap.add_argument("--report", metavar="PATH", help="Write machine-readable gate report (with exact git commit) to PATH")
    args = ap.parse_args(argv)
    repo_root = Path(__file__).resolve().parents[2]
    summary = audit_all(repo_root)
    if args.coverage:
        print(json.dumps(build_coverage_report(repo_root), indent=2))
    elif args.json:
        print(json.dumps(summary, indent=2))
    else:
        print(
            f"Corpus audit passed: gaelic_glb={summary['gaelic_glb']['clips']} clips, "
            f"hurling_glb={summary['hurling_glb']['clips']} clips, "
            f"afl_glb={summary['afl_glb']['clips']} clips, "
            f"afl_rows={summary['afl_corpus']['feature_rows']}, "
            f"gaelic_meshy={summary['gaelic_meshy_clips']}, "
            f"manifests={len(summary['manifests'])}"
        )
    if args.report:
        report = {
            "report_version": 1,
            "git_commit": _git_commit(repo_root),
            "gates": summary,
            "coverage": build_coverage_report(repo_root),
        }
        Path(args.report).write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
        print(f"Corpus quality report written to {args.report} (git_commit={report['git_commit']})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
