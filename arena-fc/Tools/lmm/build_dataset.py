#!/usr/bin/env python3
"""Learned Motion Matching (#385), step 1: the training set.

    python3 Tools/lmm/build_dataset.py [--out /tmp/lmm_data.npz]

Every frame of every clip in Data/soccer_rig.json that we are allowed to train on becomes one row:
  X  the 24 matching features the game already searches (Tools/build_motion_features.py layout),
     z-scored with the shipped database's mean/std and scaled by sqrt(weight), so distances in X
     are exactly MotionDatabase's weighted cost;
  Y  the pose: 18 local bone rotations as 6D (two rotation-matrix columns), the hips' local
     translation, and root velocity x/z + yaw rate (facing space).

Training eligibility (project rules, #385 acceptance "models pack through the licence gate"):
  - clips imported from Data/mocap/<source>/<name>.json use that file's licence.ml_training;
    only "yes" is used (SkillCorner, SoccerTrack, CMU, 100STYLE, our own Veo footage);
  - Pexels clips are never trained on (licence.ml_training = no);
  - clips with no mocap file are Sprite Forge's own procedural clips (own work: yes);
  - Mixamo is never in the rig; Meshy clips live only in the clips GLB and are not read here.
The list of clips used and their sources is written to the npz and the report, and the
trained model records it as `trained_on` for the Sprite Forge models gate.
"""
from __future__ import annotations

import argparse
import glob
import json
import os
import sys
from pathlib import Path

import numpy as np

ARENA = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ARENA / "Tools"))
import build_motion_features as BMF  # noqa: E402

RIG = ARENA / "Data" / "soccer_rig.json"
MANIFEST = ARENA / "Data" / "clips" / "clip_manifest.json"
FEATURES = ARENA / "Data" / "clips" / "motion_features.json"
MOCAP = ARENA / "Data" / "mocap"


# Folders that are another pick from a database already named: the extended CMU takes (Data/mocap/cmu_ext) are the
# same CMU Graphics Lab database under the same licence, so the model's trained_on says "cmu" for both.
SOURCE_NAMES = {"cmu_ext": "cmu"}


def licence_map():
    """clip id -> (source, ml_training) for every imported mocap clip."""
    out = {}
    for f in glob.glob(str(MOCAP / "*" / "*.json")):
        try:
            d = json.load(open(f))
        except (OSError, ValueError):
            continue
        if not isinstance(d, dict) or "name" not in d:
            continue
        lic = d.get("licence") if isinstance(d.get("licence"), dict) else {}
        out["soccer_" + d["name"]] = (SOURCE_NAMES.get(Path(f).parent.name, Path(f).parent.name),
                                      str(lic.get("ml_training", "unknown")))
    return out


def quat_to_6d(q):
    """(n,4) xyzw -> (n,6): the first two columns of the rotation matrix."""
    x, y, z, w = q[:, 0], q[:, 1], q[:, 2], q[:, 3]
    c0 = np.stack([1 - 2 * (y * y + z * z), 2 * (x * y + w * z), 2 * (x * z - w * y)], 1)
    c1 = np.stack([2 * (x * y - w * z), 1 - 2 * (x * x + z * z), 2 * (y * z + w * x)], 1)
    return np.concatenate([c0, c1], 1)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default="/tmp/lmm_data.npz")
    args = ap.parse_args()

    rig = json.load(open(RIG))
    meta_by_id = {c["id"]: c for c in json.load(open(MANIFEST))["clips"]}
    db = json.load(open(FEATURES))
    mean = np.array(db["normalization"]["mean"], np.float32)
    std = np.array(db["normalization"]["stdDev"], np.float32)
    w = np.sqrt(np.array(db["weights"], np.float32))
    bones = rig["bones"]
    names = [b["n"] for b in bones]
    bidx = {n: i for i, n in enumerate(names)}
    parents = np.array([b["p"] for b in bones], np.int32)
    heads = np.array([b["h"] for b in bones], np.float32)
    offsets = heads - np.where(parents[:, None] >= 0, heads[np.maximum(parents, 0)], 0)
    lic = licence_map()

    X, Y, starts, lengths, loops, used, skipped = [], [], [], [], [], [], []
    row = 0
    for cid in sorted(rig["clips"]):
        clip = rig["clips"][cid]
        meta = meta_by_id.get(cid)
        src, ml = lic.get(cid, ("sprite_forge_procedural", "yes"))
        if ml != "yes" or meta is None:
            skipped.append((cid, src, ml if meta else "no manifest entry"))
            continue
        n = clip["frames"]
        feats = np.array(BMF.features_for_clip(bones, bidx, clip, meta), np.float32)   # (n, 24)
        rot = np.tile(np.array([0, 0, 0, 1], np.float32), (n, len(bones), 1))
        hips_t = np.zeros((n, 3), np.float32)
        for bn, e in clip["bones"].items():
            rot[:, bidx[bn]] = np.array(e["r"], np.float32).reshape(n, 4)
            if "t" in e:
                hips_t = np.array(e["t"], np.float32).reshape(n, 3)
        rot /= np.linalg.norm(rot, axis=2, keepdims=True)
        r6 = quat_to_6d(rot.reshape(-1, 4)).reshape(n, -1)                                # (n, 108)
        rootv = feats[:, 8:11]                                                             # vx, vz, yaw rate
        Y.append(np.concatenate([r6, hips_t, rootv], 1))
        X.append((feats - mean) / std * w)
        starts.append(row); lengths.append(n); loops.append(bool(clip["loop"]))
        used.append((cid, src))
        row += n
    X = np.concatenate(X).astype(np.float32)
    Y = np.concatenate(Y).astype(np.float32)
    np.savez_compressed(args.out, X=X, Y=Y, starts=np.array(starts), lengths=np.array(lengths),
                        loops=np.array(loops), parents=parents, offsets=offsets, bone_names=np.array(names),
                        clip_ids=np.array([u[0] for u in used]), clip_sources=np.array([u[1] for u in used]),
                        feat_mean=mean, feat_std=std, feat_w=w)
    by_src = {}
    for _, s in used:
        by_src[s] = by_src.get(s, 0) + 1
    print("LMM data: %d frames (%.1f min at 30 fps) from %d clips; X %s, Y %s -> %s"
          % (len(X), len(X) / 1800, len(used), X.shape, Y.shape, args.out))
    print("  trained on:", ", ".join("%s %d" % kv for kv in sorted(by_src.items())))
    print("  left out:", ", ".join("%s (%s: %s)" % s for s in skipped) or "none")


if __name__ == "__main__":
    main()
