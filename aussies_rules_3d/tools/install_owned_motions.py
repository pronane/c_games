#!/usr/bin/env python3
"""Deterministically retarget & validate the 17 owned Aussie clips (#500).

Writes a verified candidate to tools/out/owned-squad.glb + provenance JSON by
default. Pass --install ONLY when intentionally updating public/assets/, or
--check to validate the currently shipped assets and source hashes.

Run from repo root:
    ../sfvenv/bin/python aussies_rules_3d/tools/install_owned_motions.py --check
    ../sfvenv/bin/python aussies_rules_3d/tools/install_owned_motions.py
    ../sfvenv/bin/python aussies_rules_3d/tools/install_owned_motions.py --install
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import shutil
import sys
import tempfile

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
REPO = os.path.dirname(ROOT)
sys.path[:0] = [os.path.join(REPO, "sprite_forge"), HERE]

from sforge import gltfread, motionlib, glbpack  # noqa: E402
from build_afl_motion_clips import append_clips  # noqa: E402
from afl_clip_meta import CLIP_META, OWNED_META  # noqa: E402

DEFAULT_BASE_GLB = os.path.join(ROOT, "public", "assets", "gaelic_player.glb")
DEFAULT_MANIFEST = os.path.join(ROOT, "public", "assets", "afl_motion.json")
DEFAULT_SHIPPED_PROV = os.path.join(ROOT, "public", "assets", "afl_owned_motion_sources.json")
DEFAULT_OUT_GLB = os.path.join(HERE, "out", "owned-squad.glb")
DEFAULT_OUT_PROV = os.path.join(HERE, "out", "afl_owned_motion_sources.json")


def _sha256_file(path: str) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as fh:
        for chunk in iter(lambda: fh.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def _mesh_signature(gltf_doc: dict) -> list[dict]:
    accs = gltf_doc.get("accessors", [])
    sig = []
    for m in gltf_doc.get("meshes", []):
        prims = []
        for pr in m.get("primitives", []):
            attrs = {k: accs[v]["count"] for k, v in sorted(pr.get("attributes", {}).items())}
            idx_count = accs[pr["indices"]]["count"] if "indices" in pr else None
            prims.append({"attributes": attrs, "indices": idx_count, "material": pr.get("material")})
        sig.append({"name": m.get("name"), "primitives": prims})
    return sig


def _validate_record(name: str, source_path: str, source_dir: str) -> tuple[dict, str, str | None, str | None]:
    if not os.path.isfile(source_path):
        raise FileNotFoundError(f"missing owned motion source for {name}: {source_path}")
    with open(source_path, encoding="utf-8") as fh:
        record = json.load(fh)
    lic = record.get("licence")
    if not isinstance(lic, dict) or lic.get("redistribution") != "yes" or not lic.get("spdx"):
        raise ValueError(f"unverified or non-redistributable licence for {name}: {lic!r}")
    keys = record.get("keys")
    if not isinstance(keys, list) or len(keys) < 2:
        raise ValueError(f"invalid or empty keys for {name}")
    for idx, entry in enumerate(keys):
        if not isinstance(entry, (list, tuple)) or len(entry) != 2 or not np.isfinite(float(entry[0])):
            raise ValueError(f"non-finite key timestamp in {name} at index {idx}")
        pose = entry[1]
        if not isinstance(pose, dict):
            raise ValueError(f"invalid pose dict in {name} at index {idx}")
        for bone, val in pose.items():
            if isinstance(val, (int, float)) and not np.isfinite(float(val)):
                raise ValueError(f"non-finite scalar {bone} in {name} at key {idx}")
            if isinstance(val, (list, tuple)) and not all(np.isfinite(float(x)) for x in val):
                raise ValueError(f"non-finite vector {bone} in {name} at key {idx}")

    source_sha = _sha256_file(source_path)
    meshy_rel = None
    meshy_sha = None
    meshy_src = (record.get("meshy") or {}).get("source")
    if meshy_src:
        raw_path = os.path.normpath(os.path.join(source_dir, meshy_src))
        if os.path.isfile(raw_path):
            try:
                meshy_rel = os.path.relpath(raw_path, REPO).replace("\\", "/")
            except ValueError:
                meshy_rel = meshy_src
            meshy_sha = _sha256_file(raw_path)
    return record, source_sha, meshy_rel, meshy_sha


def _load_manifest_ids(manifest_path: str) -> list[str]:
    if not os.path.isfile(manifest_path):
        raise FileNotFoundError(f"missing runtime motion manifest: {manifest_path}")
    data = json.load(open(manifest_path, encoding="utf-8"))
    return [c["id"] for c in data.get("clips", [])]


def verify_glb_contract(
    candidate_glb: str,
    base_glb: str | None = None,
    manifest_path: str = DEFAULT_MANIFEST,
    expected_owned: dict | None = None,
) -> dict:
    rig_cand = gltfread.load(candidate_glb)
    doc_cand, _ = glbpack.read_glb(candidate_glb)
    if len(doc_cand.get("skins", [])) != 1:
        raise ValueError(f"expected 1 skin, got {len(doc_cand.get('skins', []))}")
    joints = len(doc_cand["skins"][0].get("joints", []))
    if joints != 52:
        raise ValueError(f"expected 52 joints, got {joints}")

    if base_glb is not None:
        rig_base = gltfread.load(base_glb)
        doc_base, _ = glbpack.read_glb(base_glb)
        for key in ("nodes", "materials", "textures", "samplers"):
            if doc_base.get(key) != doc_cand.get(key):
                raise ValueError(f"GLB {key} changed during install")
        if _mesh_signature(doc_base) != _mesh_signature(doc_cand):
            raise ValueError("GLB mesh geometry changed during install")
        for orig_name in sorted(set(rig_base.clips) - set(OWNED_META)):
            if orig_name not in rig_cand.clips:
                raise ValueError(f"original clip dropped: {orig_name}")
            if rig_cand.clips[orig_name].frames != rig_base.clips[orig_name].frames:
                raise ValueError(
                    f"original clip frame count changed for {orig_name}: "
                    f"{rig_base.clips[orig_name].frames} -> {rig_cand.clips[orig_name].frames}"
                )

    required_ids = set(CLIP_META) | set(_load_manifest_ids(manifest_path))
    missing_req = sorted(required_ids - set(rig_cand.clips))
    if missing_req:
        raise ValueError(f"GLB missing required runtime clip(s): {missing_req}")
    for name in sorted(required_ids):
        worlds = rig_cand.clip_worlds(name)
        if not np.all(np.isfinite(worlds)):
            raise ValueError(f"non-finite clip_worlds in {name}")

    if expected_owned is not None:
        for name, expected_frames in expected_owned.items():
            if name not in rig_cand.clips:
                raise ValueError(f"owned clip missing from output: {name}")
            if rig_cand.clips[name].frames != expected_frames:
                raise ValueError(f"owned clip frame count mismatch for {name}")

    return {
        "joints": joints,
        "total_clips": len(rig_cand.clips),
        "required_clips": len(required_ids),
        "glb_sha256": _sha256_file(candidate_glb),
    }


def build_owned_squad(
    base_glb: str = DEFAULT_BASE_GLB,
    source_dir: str = motionlib.OWNED,
    out_glb: str = DEFAULT_OUT_GLB,
    provenance_out: str = DEFAULT_OUT_PROV,
    manifest_path: str = DEFAULT_MANIFEST,
    install: bool = False,
    shipped_glb: str = DEFAULT_BASE_GLB,
    shipped_prov: str = DEFAULT_SHIPPED_PROV,
) -> dict:
    if not os.path.isfile(base_glb):
        raise FileNotFoundError(f"missing base GLB: {base_glb}")
    if not install:
        if os.path.abspath(out_glb) == os.path.abspath(shipped_glb):
            raise ValueError("refusing to overwrite shipped GLB without --install")
        if os.path.abspath(provenance_out) == os.path.abspath(shipped_prov):
            raise ValueError("refusing to overwrite shipped provenance without --install")

    rig = gltfread.load(base_glb)
    clips, provenance, expected_frames = {}, {}, {}

    for name in sorted(OWNED_META):
        source_path = os.path.join(source_dir, name + ".json")
        record, source_sha, meshy_rel, meshy_sha = _validate_record(name, source_path, source_dir)
        # Explicit source directory prevents a local user library shadowing these assets.
        _, clip, report = motionlib.retarget_motion(
            name, rig, path=source_dir, root_motion="inplace", plant=False
        )
        if not (np.all(np.isfinite(clip.R)) and np.all(np.isfinite(clip.T))):
            raise ValueError(f"non-finite retarget output for {name}")
        clips[name] = clip
        expected_frames[name] = int(clip.frames)
        try:
            src_rel = os.path.relpath(source_path, REPO).replace("\\", "/")
        except ValueError:
            src_rel = source_path
        entry = {
            "source": src_rel,
            "source_sha256": source_sha,
            "licence": record["licence"],
            "retarget": report,
        }
        if meshy_rel and meshy_sha:
            entry["meshy_source"] = meshy_rel
            entry["meshy_source_sha256"] = meshy_sha
        provenance[name] = entry

    os.makedirs(os.path.dirname(os.path.abspath(out_glb)), exist_ok=True)
    os.makedirs(os.path.dirname(os.path.abspath(provenance_out)), exist_ok=True)

    fd, tmp_glb = tempfile.mkstemp(prefix="owned_cand_", suffix=".glb", dir=os.path.dirname(os.path.abspath(out_glb)))
    os.close(fd)
    try:
        append_clips(base_glb, tmp_glb, rig, clips)
        verify_report = verify_glb_contract(
            tmp_glb, base_glb=base_glb, manifest_path=manifest_path, expected_owned=expected_frames
        )
        os.replace(tmp_glb, out_glb)
    finally:
        if os.path.exists(tmp_glb):
            os.remove(tmp_glb)

    fd_p, tmp_prov = tempfile.mkstemp(
        prefix="owned_prov_", suffix=".json", dir=os.path.dirname(os.path.abspath(provenance_out))
    )
    os.close(fd_p)
    try:
        with open(tmp_prov, "w", encoding="utf-8") as fh:
            json.dump(provenance, fh, indent=1)
        os.replace(tmp_prov, provenance_out)
    finally:
        if os.path.exists(tmp_prov):
            os.remove(tmp_prov)

    if install:
        if os.path.abspath(out_glb) != os.path.abspath(shipped_glb):
            shutil.copyfile(out_glb, shipped_glb)
        if os.path.abspath(provenance_out) != os.path.abspath(shipped_prov):
            shutil.copyfile(provenance_out, shipped_prov)

    return {
        "installed": bool(install),
        "out_glb": out_glb,
        "provenance_out": provenance_out,
        "owned_clips": len(clips),
        **verify_report,
    }


def verify_shipped_provenance(
    glb_path: str = DEFAULT_BASE_GLB,
    provenance_path: str = DEFAULT_SHIPPED_PROV,
    source_dir: str = motionlib.OWNED,
    manifest_path: str = DEFAULT_MANIFEST,
) -> dict:
    if not os.path.isfile(provenance_path):
        raise FileNotFoundError(f"missing provenance file: {provenance_path}")
    prov = json.load(open(provenance_path, encoding="utf-8"))
    if set(prov) != set(OWNED_META):
        raise ValueError(f"provenance clip set mismatch: {sorted(set(OWNED_META) ^ set(prov))}")
    for name in sorted(OWNED_META):
        entry = prov[name]
        source_path = os.path.join(source_dir, name + ".json")
        record, source_sha, meshy_rel, meshy_sha = _validate_record(name, source_path, source_dir)
        if entry.get("source_sha256") != source_sha:
            raise ValueError(
                f"source_sha256 mismatch for {name}: recorded={entry.get('source_sha256')} actual={source_sha}"
            )
        if entry.get("licence", {}).get("redistribution") != "yes" or not entry.get("licence", {}).get("spdx"):
            raise ValueError(f"invalid recorded licence for {name}")
        if meshy_sha and entry.get("meshy_source_sha256") != meshy_sha:
            raise ValueError(
                f"meshy_source_sha256 mismatch for {name}: recorded={entry.get('meshy_source_sha256')} actual={meshy_sha}"
            )
    contract = verify_glb_contract(glb_path, manifest_path=manifest_path)
    return {"checked": len(prov), **contract}


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--base-glb", default=DEFAULT_BASE_GLB)
    ap.add_argument("--source-dir", default=motionlib.OWNED)
    ap.add_argument("--manifest", default=DEFAULT_MANIFEST)
    ap.add_argument("--out", default=DEFAULT_OUT_GLB)
    ap.add_argument("--provenance-out", default=None)
    ap.add_argument("--install", action="store_true", help="install verified candidate to public/assets/")
    ap.add_argument("--check", action="store_true", help="verify shipped GLB, sources, hashes, and provenance")
    args = ap.parse_args(argv)

    if args.check:
        prov_path = args.provenance_out or DEFAULT_SHIPPED_PROV
        rep = verify_shipped_provenance(
            glb_path=args.base_glb,
            provenance_path=prov_path,
            source_dir=args.source_dir,
            manifest_path=args.manifest,
        )
        print(
            f"Verified {rep['checked']} owned clips, {rep['total_clips']} total clips, "
            f"{rep['joints']} joints (sha256={rep['glb_sha256'][:12]})"
        )
        return 0

    prov_out = args.provenance_out or (DEFAULT_SHIPPED_PROV if args.install else DEFAULT_OUT_PROV)
    rep = build_owned_squad(
        base_glb=args.base_glb,
        source_dir=args.source_dir,
        out_glb=args.out,
        provenance_out=prov_out,
        manifest_path=args.manifest,
        install=args.install,
    )
    mode = "Installed" if rep["installed"] else "Built candidate"
    print(
        f"{mode} {rep['owned_clips']} owned clips -> {rep['out_glb']}; "
        f"{rep['total_clips']} total clips, {rep['joints']} joints (sha256={rep['glb_sha256'][:12]})"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
