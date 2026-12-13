"""sforge.transplant: elbow coupling, trunk livening and upper-body transplant on gait loops (Arena FC #758,
owner 13 Dec 2026: "arms stuck out in front ... The players look a bit too stiff").

Runs on a synthetic GLB: an 18-bone-style chain with two one-second run loops - a 'procedural' one whose elbow
opens as the arm swings forward (the forearm held level, the fault found in Sprite Forge's own run cycles) and a
'mocap' donor whose elbow closes as the arm comes forward."""
import os
import sys
import tempfile

import numpy as np

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
from sforge import skinfit as SF, transplant as TP  # noqa: E402

fails = []


def rec(name, ok, detail=""):
    print(("PASS  " if ok else "FAIL  ") + name + ("" if ok else "  " + str(detail)))
    if not ok:
        fails.append(name)


BONES = [("Hips", None, (0, .99, 0)), ("Spine", "Hips", (0, 1.13, 0)), ("Chest", "Spine", (0, 1.33, 0)),
         ("Neck", "Chest", (0, 1.52, 0)), ("LUpperArm", "Chest", (-.2, 1.43, 0)), ("LForearm", "LUpperArm", (-.21, 1.15, 0)),
         ("LHand", "LForearm", (-.24, .88, 0)), ("RUpperArm", "Chest", (.2, 1.43, 0)), ("RForearm", "RUpperArm", (.21, 1.15, 0)),
         ("RHand", "RForearm", (.24, .88, 0)), ("LThigh", "Hips", (-.1, .89, 0)), ("LShin", "LThigh", (-.12, .5, 0)),
         ("LFoot", "LShin", (-.13, .09, 0)), ("RThigh", "Hips", (.1, .89, 0)), ("RShin", "RThigh", (.12, .5, 0)),
         ("RFoot", "RShin", (.13, .09, 0))]
NAMES = [b[0] for b in BONES]
POS = {b[0]: np.array(b[2], float) for b in BONES}


def qx(deg):
    a = np.radians(deg) / 2
    return np.array([np.sin(a), 0, 0, np.cos(a)])


def build(path):
    T = np.linspace(0, 1, 31).astype(np.float32)
    ph = 2 * np.pi * T
    tracks = {}
    # 'proc': legs swing (thigh pitch), arms swing opposite, elbow OPENS as the arm comes forward (forearm level)
    for name, elbow_sign in (("proc", -2.0), ("mocap", 1.0)):
        tr = {}
        tr["LThigh"] = [qx(-30 * np.sin(p)) for p in ph]                       # + forward = rotation about -X
        tr["RThigh"] = [qx(30 * np.sin(p)) for p in ph]
        armL = 30 * np.sin(ph)                                                  # L arm forward when R leg forward
        tr["LUpperArm"] = [qx(-a) for a in armL]
        tr["RUpperArm"] = [qx(a) for a in armL]
        tr["LForearm"] = [qx(-(90 + elbow_sign * .5 * a)) for a in armL]
        tr["RForearm"] = [qx(-(90 - elbow_sign * .5 * a)) for a in armL]
        tr["Spine"] = [np.array([0, 0, 0, 1.0])] * len(T)
        tr["Chest"] = [np.array([0, 0, 0, 1.0])] * len(T)
        tr["Hips"] = [np.array([0, 0, 0, 1.0])] * len(T)
        tracks[name] = tr
    nodes = []
    for name, parent, p in BONES:
        rel = np.array(p) - (POS[parent] if parent else 0)
        nodes.append({"name": name, "translation": [float(x) for x in rel]})
    for i, (name, parent, _) in enumerate(BONES):
        if parent:
            nodes[NAMES.index(parent)].setdefault("children", []).append(i)
    j = {"asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": [0]}], "nodes": nodes, "animations": [],
         "accessors": [], "bufferViews": [], "buffers": [{"byteLength": 0}]}
    binc = bytearray()
    for name, tr in tracks.items():
        a = {"name": name, "channels": [], "samplers": []}
        tin = TP._append(j, binc, T, 5126, "SCALAR", minmax=True)
        for bone, qs in tr.items():
            enc = np.clip(np.round(np.array(qs) * 32767), -32767, 32767).astype(np.int16)
            tout = TP._append(j, binc, enc, 5122, "VEC4", normalized=True)
            a["samplers"].append({"input": tin, "output": tout, "interpolation": "LINEAR"})
            a["channels"].append({"sampler": len(a["samplers"]) - 1, "target": {"node": NAMES.index(bone), "path": "rotation"}})
        j["animations"].append(a)
    j["buffers"][0]["byteLength"] = len(binc)
    SF.write_glb(path, j, binc)


def world_rot(clip, j, bone, t):
    par = SF._parents(j)
    idx = {n["name"]: i for i, n in enumerate(j["nodes"])}
    R = np.eye(3)
    chain = []
    i = idx[bone]
    while True:
        chain.append(i)
        if i not in par:
            break
        i = par[i]
    for i in reversed(chain):
        q = clip.sample(j["nodes"][i]["name"], "rotation", t)
        R = R @ (TP._quat_mat(q / np.linalg.norm(q)) if q is not None else np.eye(3))
    return R


def forearm_pitches(path, anim, side="L"):
    j, b = SF.read_glb(path)
    a = [x for x in j["animations"] if x["name"] == anim][0]
    c = TP._Clip(j, b, a)
    arm, fore = [], []
    for t in np.linspace(0, 1, 25):
        Ru = world_rot(c, j, side + "UpperArm", t)
        Rf = world_rot(c, j, side + "Forearm", t)
        du, df = Ru @ np.array([0, -1.0, 0]), Rf @ np.array([0, -1.0, 0])
        arm.append(np.degrees(np.arctan2(du[2], -du[1])))
        fore.append(np.degrees(np.arctan2(df[2], -df[1])))
    return np.array(arm), np.array(fore), j, c


with tempfile.TemporaryDirectory() as td:
    src = os.path.join(td, "clips.glb")
    build(src)
    arm, fore, _, _ = forearm_pitches(src, "proc")
    rec("fixture: the procedural loop's forearm is held level (sweep under 10 deg)", np.ptp(fore) < 10, np.ptp(fore))
    TP.couple_elbows(src, {"proc": 5.3}, log=None)
    arm2, fore2, _, _ = forearm_pitches(src, "proc")
    rec("couple_elbows: the forearm now sweeps 55+ deg, rising as the arm comes forward",
        np.ptp(fore2) >= 55 and np.corrcoef(arm2, fore2)[0, 1] > .9, (np.ptp(fore2), np.corrcoef(arm2, fore2)[0, 1]))
    rec("couple_elbows: the shoulder swing itself is untouched", np.allclose(arm, arm2, atol=.5))
    size1 = os.path.getsize(src)
    TP.couple_elbows(src, {"proc": 5.3}, log=None)
    rec("couple_elbows is idempotent (the file does not grow on a re-run)", os.path.getsize(src) == size1)
    # trunk
    j0, b0 = SF.read_glb(src)
    c0 = TP._Clip(j0, b0, [x for x in j0["animations"] if x["name"] == "proc"][0])
    thigh0 = [world_rot(c0, j0, "LThigh", t) for t in np.linspace(0, 1, 11)]
    TP.liven_trunk(src, {"proc": 5.3}, log=None)
    j1, b1 = SF.read_glb(src)
    c1 = TP._Clip(j1, b1, [x for x in j1["animations"] if x["name"] == "proc"][0])
    thigh1 = [world_rot(c1, j1, "LThigh", t) for t in np.linspace(0, 1, 11)]
    rec("liven_trunk: the thighs keep their world orientation (legs and foot plants unchanged)",
        max(np.abs(a - b).max() for a, b in zip(thigh0, thigh1)) < .01)
    yaw = []
    for t in np.linspace(0, 1, 25):
        R = world_rot(c1, j1, "Chest", t)
        x = R @ np.array([1.0, 0, 0])
        yaw.append(np.degrees(np.arctan2(x[2], x[0])))
    hip_roll = []
    for t in np.linspace(0, 1, 25):
        x = world_rot(c1, j1, "Hips", t) @ np.array([1.0, 0, 0])
        hip_roll.append(np.degrees(np.arctan2(x[1], x[0])))
    rec("liven_trunk: the shoulders counter-turn (8+ deg) and the pelvis drops (6+ deg) over a stride",
        np.ptp(yaw) >= 8 and np.ptp(hip_roll) >= 6, (np.ptp(yaw), np.ptp(hip_roll)))
    size2 = os.path.getsize(src)
    TP.liven_trunk(src, {"proc": 5.3}, log=None)
    j2, b2 = SF.read_glb(src)
    c2 = TP._Clip(j2, b2, [x for x in j2["animations"] if x["name"] == "proc"][0])
    rec("liven_trunk is idempotent (same file size, same trunk keys)", os.path.getsize(src) == size2
        and np.allclose(world_rot(c2, j2, "Chest", .3), world_rot(c1, j1, "Chest", .3), atol=1e-3))
    # upper-body transplant
    rep = TP.transplant_upper(src, {"proc": "mocap"}, log=None)
    arm3, fore3, _, _ = forearm_pitches(src, "proc")
    rec("transplant_upper: the target loop gets the donor's arm action (forearm sweeping with the arm)",
        np.corrcoef(arm3, fore3)[0, 1] > .8 and np.ptp(fore3) > 40, (np.corrcoef(arm3, fore3)[0, 1], np.ptp(fore3)))
    rec("transplant_upper: heel strike times found for both loops", "proc" in rep and len(rep["proc"]) == 2)

rec("elbow and trunk styles grow with pace", TP.elbow_style(6)[1] >= TP.elbow_style(3)[1] >= TP.elbow_style(1)[1]
    and TP.trunk_style(6)[1] >= TP.trunk_style(3)[1] >= TP.trunk_style(1)[1])
# 13 Dec (owner: "they don't run as stiff as that"): loops get only the trunk motion they are short of
_y, _t, _d, _ = TP.trunk_style(5.5); _gs = TP.trunk_gains(5.5, 0.0, 0.0)
rec("trunk_gains: a square, upright loop gets enough to reach the footballer targets", _gs[0] * 2 * (2 * _y + _t) >= 25.9 and _gs[1] * 2 * _d >= 5.9, _gs)
rec("trunk_gains: a loop already loose gets none", TP.trunk_gains(3.0, 35.0, 9.0) == (0.0, 0.0))
_g = TP.trunk_gains(3.0, 16.0, 6.0)
rec("trunk_gains: a loop short of shoulder turn only gets turn, not drop", 0 < _g[0] < 1 and _g[1] == 0.0, _g)
# the added pelvic drop is lined up with a clip's own roll, so it adds to it rather than cancelling it
_T = np.linspace(0, 1.0, 31)[:-1]
for _lag in (0.0, 1.3, 2.6):
    _own = [TP._q_axis([0, 0, 1], 3.0 * np.sin(2 * np.pi * t + _lag)) for t in _T]
    _psi = TP.drop_phase(_own, 0.0, 1.0, _T)
    _ph = 2 * np.pi * _T
    _new = [TP._qmul(q, TP._q_axis([0, 0, 1], -2.0 * np.sin(p + np.pi / 4 - _psi))) for q, p in zip(_own, _ph)]
    _r0, _r1 = np.ptp(TP._roll_signal(_own)), np.ptp(TP._roll_signal(_new))
    rec("drop_phase: added drop reinforces the clip's own roll (own lag %.1f rad)" % _lag, _r1 > _r0 + 3.5, (_r0, _r1))
print("%d checks, %d failed" % (17, len(fails)))
sys.exit(1 if fails else 0)
