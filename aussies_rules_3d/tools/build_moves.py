#!/usr/bin/env python3
"""Build public/assets/afl_moves.glb: a small animation library for the squad skeleton (no meshes).

The clips are fitted to the same 52 joints as afl_player.glb, so any squad file can play them. Keeping them in
their own file follows Arena FC (soccer_clips.glb, #557): moves can change without touching the player model.

    python3 aussies_rules_3d/tools/build_moves.py            # writes the GLB and afl_moves.json
    python3 aussies_rules_3d/tools/build_moves.py --check    # rebuild and compare with the shipped files

Needs numpy only. Sources and licences are written to afl_moves.json.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import struct
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
REPO = os.path.dirname(ROOT)
sys.path.insert(0, os.path.join(REPO, "sprite_forge"))
from sforge import gltfread, motionlib  # noqa: E402
from sforge.rigrec import strip_root_motion  # noqa: E402

ASSETS = os.path.join(ROOT, "public", "assets")
PLAYER = os.path.join(ASSETS, "afl_player.glb")

# id: source clip, part of it to keep (seconds), category, ball state, what marks the contact
MOVES = {
    "afl_running_kick": dict(clip="kick_run", keep=(0.10, 1.15), category="Kick", ball="Possessed", contact="kick",
                             ground=True, about="captured running kick: long back-lift, high follow-through"),
    "afl_overhead_mark": dict(motion="mz_gaelic_contest_high_ball", keep=(0.30, 1.70), category="Approach",
                              ball="Aerial", contact="reach", about="jumps and takes the ball above his head"),
    "afl_leaping_mark": dict(motion="mz_rugby_lineout", keep=(0.35, 1.75), category="Approach", ball="Aerial",
                             contact="reach", about="deep crouch and a straight leap, both arms overhead"),
    # Several captures in a row: (motion, from, to, speed). Neighbours are cross-faded over JOIN frames.
    "afl_wrap_tackle": dict(parts=(("mz_rugby_tackle", 0.75, 2.45, 1.0), ("mz_rugby_get_up", 1.70, 2.75, 1.4)),
                            category="Tackle", ball="Contested", contact="tackle",
                            about="long step in, arms round the ball carrier, down on one knee with him, up again"),
    "afl_tackled_forward": dict(parts=(("mz_soccer_fall_tripped", 0.25, 1.35, 1.2), ("mz_soccer_get_up", 0.85, 2.60, 1.55)),
                                category="Recovery", ball="None", contact=None,
                                about="brought down from behind: knees, chest, then up off his hands"),
    "afl_tackled_back": dict(parts=(("mz_soccer_fall_pushed", 0.35, 1.45, 1.2), ("mz_rugby_get_up", 0.55, 2.75, 1.9)),
                             category="Recovery", ball="None", contact=None,
                             about="driven onto his back, sits up and gets to his feet"),
}
JOIN = 7


def sha(path):
    return hashlib.sha256(open(path, "rb").read()).hexdigest()


def worlds(rig, clip):
    """Joint positions per frame, root motion removed as the game plays it."""
    keep = rig.clips.get("_tmp")
    rig.clips["_tmp"] = clip
    try:
        return np.asarray(rig.clip_worlds("_tmp"))
    finally:
        if keep is None:
            del rig.clips["_tmp"]
        else:
            rig.clips["_tmp"] = keep


def retarget(name, rig):
    """One owned capture on the squad skeleton, with where it came from."""
    path = os.path.join(motionlib.OWNED, name + ".json")
    record = json.load(open(path, encoding="utf-8"))
    if record["licence"].get("redistribution") != "yes":
        raise SystemExit("%s may not be redistributed" % name)
    _, clip, _ = motionlib.retarget_motion(name, rig, path=motionlib.OWNED, root_motion="inplace", plant=False)
    return clip, dict(motion=os.path.relpath(path, REPO).replace(os.sep, "/"), sha256=sha(path), licence=record["licence"])


def resample(a, at):
    """Rows of `a` at fractional frames, straight-line between neighbours."""
    lo = np.clip(np.floor(at).astype(int), 0, len(a) - 2)
    w = (at - lo).reshape((-1,) + (1,) * (a.ndim - 1))
    b = a[lo + 1]
    if a.shape[-1] == 4:                  # quaternions: the short way round
        b = np.where((a[lo] * b).sum(-1, keepdims=True) < 0, -b, b)
    out = a[lo] * (1 - w) + b * w
    return out / np.linalg.norm(out, axis=-1, keepdims=True) if a.shape[-1] == 4 else out


def join(rig, parts):
    """Play several captures one after another, cross-faded, as a single clip."""
    R = T = None
    sources = []
    for name, a, b, speed in parts:
        clip, source = retarget(name, rig)
        sources.append(source)
        at = np.arange(a * clip.fps, min(b * clip.fps, clip.frames - 1), speed)
        r = resample(np.asarray(clip.R, np.float64), at)
        t = resample(np.asarray(strip_root_motion(rig, clip), np.float64), at)
        if R is None:
            R, T = r, t
            continue
        w = np.linspace(0, 1, JOIN + 2)[1:-1].reshape(-1, 1, 1)
        w = w * w * (3 - 2 * w)
        old, new = R[-JOIN:], r[:JOIN]
        new = np.where((old * new).sum(-1, keepdims=True) < 0, -new, new)
        mid = old * (1 - w) + new * w
        mid /= np.linalg.norm(mid, axis=-1, keepdims=True)
        R = np.concatenate([R[:-JOIN], mid, r[JOIN:]])
        T = np.concatenate([T[:-JOIN], T[-JOIN:] * (1 - w) + t[:JOIN] * w, t[JOIN:]])
    clip = type(clip)(**{**clip.__dict__, "R": R.astype(np.float32), "T": T.astype(np.float32)})
    return clip, sources


def build(rig):
    ix = {b: i for i, b in enumerate(rig.bones)}
    out, meta = {}, []
    for name, m in MOVES.items():
        if "parts" in m:
            clip, source = join(rig, m["parts"])
            m = dict(m, keep=(0, 99))
        elif "clip" in m:
            clip = rig.clips[m["clip"]]
            source = dict(asset="aussies_rules_3d/public/assets/afl_player.glb", clip=m["clip"],
                          licence="see afl_player.PROVENANCE.json")
        else:
            clip, source = retarget(m["motion"], rig)
        a, b = (int(round(t * clip.fps)) for t in m["keep"])
        b = min(b, clip.frames - 1)
        R = np.array(clip.R[a:b + 1], np.float32)
        T = np.array(strip_root_motion(rig, clip)[a:b + 1], np.float32)
        cut = type(clip)(**{**clip.__dict__, "R": R, "T": T}) if hasattr(clip, "__dict__") else clip._replace(R=R, T=T)
        W = worlds(rig, cut)
        P = W[:, :, :3, 3] if W.ndim == 4 else W
        feet = np.minimum(P[:, ix["foot_l"], 1], P[:, ix["foot_r"], 1])
        if m.get("ground"):
            # The capture hops through the strike. Bring the standing foot most of the way down to the grass.
            root = rig.meta.get("hips_index", 0)
            drop = 0.85 * np.maximum(0, feet - 0.10)
            k = np.array([1, 2, 3, 2, 1], float) / 9
            T[:, root, 1] -= np.convolve(np.pad(drop, 2, mode="edge"), k, "valid")
            W = worlds(rig, cut)
            P = W[:, :, :3, 3] if W.ndim == 4 else W
        if m["contact"] == "kick":        # on the way up, once the boot is out in front of the body
            ahead = P[:, ix["foot_r"], 2] - P[:, ix["pelvis"], 2]
            swing = int(np.argmax(np.gradient(ahead)))
            at = swing + int(np.argmax(ahead[swing:] >= 0.45))
        elif m["contact"] == "reach":     # hands at their highest
            at = int(np.argmax(P[:, ix["hand_l"], 1] + P[:, ix["hand_r"], 1]))
        elif m["contact"] is None:        # nothing is struck or caught
            at = 0
        else:                             # both hands out in front: he has hold of his man
            hands = np.minimum(P[:, ix["hand_l"], 2], P[:, ix["hand_r"], 2]) - P[:, ix["pelvis"], 2]
            at = int(np.argmax(hands >= 0.35))
        n = len(R)
        out[name] = (R, T, clip.fps)
        meta.append(dict(id=name, category=m["category"], ballState=m["ball"], contactFraction=round(at / (n - 1), 4) if m["contact"] else -1,
                         footPlantFrames=[], footPlantSides=[], rootVelocityX=0.0, rootVelocityZ=0.0, preferredSpeed=0.0,
                         preferredTurnRate=0.0, tags=["dedicated", "library"], boneCount=len(rig.bones), loop=False,
                         duration=round((n - 1) / clip.fps, 6), about=m["about"], source=source))
        print("%-18s %3d frames, contact at %.2f, hands up to %.2f m, lowest foot %.2f to %.2f m" % (
            name, n, at / (n - 1), P[at, ix["hand_r"], 1], feet.min(), feet.max()))
    return out, meta


def write_glb(path, rig, clips):
    doc = json.loads(json.dumps({k: v for k, v in _json(PLAYER).items() if k in ("asset", "nodes", "scenes", "scene")}))
    names = [n.get("name") for n in doc["nodes"]]
    keep = [i for i, n in enumerate(doc["nodes"]) if n.get("name") in rig.bones or n.get("name") == "RootNode"]
    where = {old: new for new, old in enumerate(keep)}
    nodes = []
    for i in keep:
        n = {k: v for k, v in doc["nodes"][i].items() if k in ("name", "translation", "rotation", "scale", "children")}
        if "children" in n:
            n["children"] = [where[c] for c in n["children"] if c in where]
            if not n["children"]:
                del n["children"]
        nodes.append(n)
    child = {c for n in nodes for c in n.get("children", [])}
    buf, views, accs = bytearray(), [], []

    def add(arr, kind):
        arr = np.ascontiguousarray(arr, np.float32)
        views.append(dict(buffer=0, byteOffset=len(buf), byteLength=arr.nbytes))
        a = dict(bufferView=len(views) - 1, componentType=5126, count=len(arr), type=kind)
        if kind == "SCALAR":
            a.update(min=[float(arr.min())], max=[float(arr.max())])
        buf.extend(arr.tobytes())
        accs.append(a)
        return len(accs) - 1

    anims, root = [], rig.meta.get("hips_index", 0)
    for name, (R, T, fps) in clips.items():
        t = add(np.arange(len(R)) / fps, "SCALAR")
        samplers, channels = [], []
        for i, bone in enumerate(rig.bones):
            node = where[names.index(bone)]
            samplers.append(dict(input=t, output=add(R[:, i], "VEC4"), interpolation="LINEAR"))
            channels.append(dict(sampler=len(samplers) - 1, target=dict(node=node, path="rotation")))
            if i == root or rig.parent[i] < 0:
                samplers.append(dict(input=t, output=add(T[:, i], "VEC3"), interpolation="LINEAR"))
                channels.append(dict(sampler=len(samplers) - 1, target=dict(node=node, path="translation")))
        anims.append(dict(name=name, channels=channels, samplers=samplers))
    gl = dict(asset=dict(version="2.0", generator="aussies_rules_3d/tools/build_moves.py"), scene=0,
              scenes=[dict(nodes=[i for i in range(len(nodes)) if i not in child])], nodes=nodes, animations=anims,
              accessors=accs, bufferViews=views, buffers=[dict(byteLength=len(buf))])
    js = json.dumps(gl, separators=(",", ":")).encode()
    js += b" " * (-len(js) % 4)
    with open(path, "wb") as f:
        f.write(struct.pack("<III", 0x46546C67, 2, 28 + len(js) + len(buf)))
        f.write(struct.pack("<II", len(js), 0x4E4F534A) + js)
        f.write(struct.pack("<II", len(buf), 0x004E4942) + bytes(buf))


def _json(path):
    b = open(path, "rb").read()
    return json.loads(b[20:20 + struct.unpack("<I", b[12:16])[0]])


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--out", default=ASSETS)
    a = ap.parse_args()
    out = os.path.join(HERE, "out") if a.check else a.out
    os.makedirs(out, exist_ok=True)
    rig = gltfread.load(PLAYER)
    clips, meta = build(rig)
    glb, js = os.path.join(out, "afl_moves.glb"), os.path.join(out, "afl_moves.json")
    write_glb(glb, rig, clips)
    with open(js, "w", encoding="utf-8") as f:
        json.dump(dict(version=1, clips=meta), f, indent=1)
        f.write("\n")
    if a.check:
        for n in ("afl_moves.glb", "afl_moves.json"):
            if sha(os.path.join(out, n)) != sha(os.path.join(ASSETS, n)):
                raise SystemExit("%s differs from a fresh build" % n)
        print("shipped moves match a fresh build")
    print("%s: %.0f kB" % (glb, os.path.getsize(glb) / 1000))


if __name__ == "__main__":
    main()
