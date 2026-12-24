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
from sforge import bonemap, gltfread, motionlib, officials, pitchside, retarget as rt, rigrec  # noqa: E402
from sforge.motions import K, P, STAND, Motion  # noqa: E402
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
    "afl_ruck_tap": dict(motion="mz_hurling_strikes_high_catch", keep=(0.57, 1.85), category="Approach", ball="Aerial",
                         contact="tap", about="a ruckman's leap: crouch, straight up, right arm at full stretch, hand over the ball"),
    "afl_spoil": dict(motion="mz_gaelic_fist_shoot", keep=(0.50, 1.80), category="Approach", ball="Aerial",
                      contact="tap", about="a defender's spoil: up on one leg, right fist over the pack, left arm low"),
    "afl_fend_off": dict(motion="mz_rugby_hand_off", keep=(0.55, 1.50), category="Tackle", ball="Contested",
                         contact="fend", about="runs on with the ball held in, right arm straight out into the tackler"),
    "afl_fend_off_left": dict(motion="mz_rugby_hand_off", keep=(0.55, 1.50), category="Tackle", ball="Contested",
                              contact="fend_left", mirror=True, about="the same, left and right swapped"),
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
    # After a goal. None of these strikes or catches anything.
    "afl_goal_roar": dict(motion="mz_gaelic_celebrate_goal", keep=(0.15, 2.0), category="Conduct", ball="None",
                          contact=None, about="the kicker: a stride out of it, both fists thrown up"),
    "afl_goal_fist": dict(motion="mz_hurling_fist_pump", keep=(0.0, 1.9), category="Conduct", ball="None",
                          contact=None, about="low fist pump, knees bent"),
    "afl_goal_embrace": dict(motion="mz_soccer_team_huddle", keep=(0.35, 2.4), category="Conduct", ball="None",
                             contact=None, about="arm round a team-mate's shoulders"),
    "afl_goal_high_five": dict(motion="mz_soccer_high_five", keep=(0.1, 1.6), category="Conduct", ball="None",
                               contact=None, about="hand up to slap a team-mate's"),
    "afl_hands_on_head": dict(motion="mz_soccer_hands_on_head", keep=(0.1, 2.4), category="Conduct", ball="None",
                              contact=None, about="a beaten defender, hands to his head"),
    "afl_applaud": dict(motion="mz_gaelic_applaud", keep=(0.1, 2.2), category="Conduct", ball="None",
                        contact=None, about="claps above his head"),
}
JOIN = 7

# Umpires and bench staff. Poses are typed in Sprite Forge's own pose channels, the way its officials pack does it:
# arm = (raise forward, raise sideways, twist) in degrees, elbow = bend.
ALERT = officials.ALERT
LOW = dict(arm_L=(34, -10, 0), arm_R=(34, -10, 0), elbow_L=70, elbow_R=70)               # ball in both hands
DIP = dict(arm_L=(16, -6, 0), arm_R=(16, -6, 0), elbow_L=40, elbow_R=40, hips=(16, 0, 0), leg_L=(34, 6, 0),
           leg_R=(30, 6, 0), knee_L=52, knee_R=48, neck=(-14, 0, 0))
POINT = dict(arm_X=(26, 2, 0), elbow_X=66)                                                # forearm level, finger out


def both(pose):
    return {k.replace("_X", s): v for k, v in pose.items() for s in ("_L", "_R")}


def right(pose):
    return {k.replace("_X", "_R"): v for k, v in pose.items()}


SIGNALS = {   # id: (keys, seconds, the fraction where it happens, about)
    "ump_ball_up": (K((0.0, P(ALERT, LOW)), (0.45, P(ALERT, LOW)), (0.62, P(ALERT, DIP)),
                      (0.75, P(STAND, arm_L=(150, -8, 0), arm_R=(150, -8, 0), elbow_L=12, elbow_R=12, chest=(-4, 0, 0),
                               neck=(-16, 0, 0))),
                      (0.88, P(STAND, arm_L=(168, 4, 0), arm_R=(168, 4, 0), elbow_L=4, elbow_R=4, neck=(-20, 0, 0))),
                      (1.0, P(ALERT))), 2.0, 0.75, "field umpire holds the ball, dips and throws it straight up"),
    "ump_throw_in": (K((0.0, P(ALERT, LOW)), (0.4, P(ALERT, LOW)), (0.58, P(ALERT, DIP)),
                       (0.75, P(STAND, arm_L=(170, -6, 0), arm_R=(170, -6, 0), elbow_L=8, elbow_R=8, spine=(-8, 0, 0),
                                chest=(-10, 0, 0), neck=(-12, 0, 0))),
                       (0.86, P(STAND, arm_L=(186, 6, 0), arm_R=(186, 6, 0), elbow_L=16, elbow_R=16, spine=(-10, 0, 0),
                                chest=(-12, 0, 0), neck=(-14, 0, 0))),
                       (1.0, P(ALERT))), 1.6, 0.75, "boundary umpire, back to the play, throws the ball in over his head"),
    "ump_goal": (K((0.0, P(ALERT)), (0.16, P(ALERT, both(POINT))), (0.85, P(ALERT, both(POINT))), (1.0, P(ALERT))),
                 2.2, 0.16, "goal umpire: a goal, both index fingers out in front"),
    "ump_behind": (K((0.0, P(ALERT)), (0.18, P(ALERT, right(POINT))), (0.85, P(ALERT, right(POINT))), (1.0, P(ALERT))),
                   1.9, 0.18, "goal umpire: a behind, one finger out in front"),
    "ump_free": (officials.CLIPS["ref_direct"]["keys"], 1.4, 0.3, "field umpire: free kick, arm out the way it goes"),
    "staff_stand": (pitchside.CLIPS["staff_stand"]["keys"], 4.0, 0, "bench staff, hands on hips"),
    "staff_shout": (pitchside.CLIPS["manager_shout"]["keys"], 3.2, 0, "coach calling out to his players"),
}


def signals(rig):
    """The umpire and staff moves on the squad skeleton: posed on Sprite Forge's mannequin, then fitted."""
    man = rigrec.from_mannequin(clips=[])
    man_map, rig_map = bonemap.detect(man), bonemap.detect(rig)
    out, meta = {}, []
    for name, (keys, seconds, at, about) in SIGNALS.items():
        posed = rigrec.motion_clip(man, name, loop=False, duration=seconds, motion=Motion(name, keys=keys))
        clip, _ = rt.retarget(man, man_map, posed, rig, rig_map, name=name)
        out[name] = (np.array(clip.R, np.float32), np.array(strip_root_motion(rig, clip), np.float32), clip.fps)
        meta.append(dict(id=name, category="Conduct", ballState="None", contactFraction=-1, signalFraction=at,
                         footPlantFrames=[], footPlantSides=[], rootVelocityX=0.0, rootVelocityZ=0.0, preferredSpeed=0.0,
                         preferredTurnRate=0.0, tags=["dedicated", "library"], boneCount=len(rig.bones), loop=False,
                         duration=round((clip.frames - 1) / clip.fps, 6), about=about,
                         source=dict(asset="typed poses in aussies_rules_3d/tools/build_moves.py or sprite_forge/sforge",
                                     licence="own work, no capture")))
        print("%-18s %3d frames" % (name, clip.frames))
    return out, meta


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


def mirrored(rig, clip):
    """Left and right swapped: every joint takes its opposite number's movement away from the bind pose."""
    flip = np.diag([-1.0, 1.0, 1.0, 1.0])
    W, bind = worlds(rig, clip), np.asarray(rig.bind, float)
    out = np.empty_like(W)
    for i, bone in enumerate(rig.bones):
        other = {"_l": "_r", "_r": "_l"}.get(bone[-2:])
        j = rig.bones.index(bone[:-2] + other) if other else i
        out[:, i] = flip @ (W[:, j] @ np.linalg.inv(bind[j])) @ flip @ bind[i]
    return rig.clip_from_worlds(clip.name, out, fps=clip.fps, loop=False)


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
            if m.get("mirror"):
                clip = mirrored(rig, clip)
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
        elif m["contact"] == "tap":       # the last moment his hand is still up at full stretch
            hand = P[:, ix["hand_r"], 1]
            at = int(np.nonzero(hand >= hand.max() - 0.04)[0][-1])
        elif m["contact"] in ("fend", "fend_left"):  # his arm at its straightest
            arm = ix["hand_l" if m["contact"] == "fend_left" else "hand_r"]
            at = int(np.argmax(P[:, arm, 2] - P[:, ix["pelvis"], 2]))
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
    more, more_meta = signals(rig)
    clips.update(more)
    meta += more_meta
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
