"""Upper-body transplant between gait loops (Arena FC #758, owner 13 Dec 2026: "The players run without their arms
moving sometimes it's just their arms stuck out in front ... The players look a bit too stiff").

Procedurally built run cycles (Sprite Forge soccer_motions) have well-behaved legs - stride, cadence, foot plants
tuned for the game - but a mannequin's upper body: forearms held level in front, an upright, unturning trunk.
Motion-captured runs have a real runner's upper body (arms pumping from the shoulder, elbows opening behind and
closing in front, the trunk leaning and counter-rotating against the hips) but legs that fit the game less well.
`transplant_upper` keeps the target loop's legs and puts the donor loop's spine, chest, neck and arms on it,
phase-locked to the stride: both loops are timed from the moment the left foot is furthest forward (heel strike),
so the donor's right arm comes forward as the target's left foot does.

    from sforge import transplant
    transplant.transplant_upper("clips.glb", {"soccer_sprint": "soccer_cx_sprint_0904"})

Works on any GLB whose clips animate an Arena / Sprite Forge 18-bone skeleton (rotation tracks; Hips translation).
New keys are written at `fps`, as normalised 16-bit quaternions like the rest of the clips file.
"""
from __future__ import annotations

import numpy as np

from . import skinfit as SF

UPPER_BONES = ("Spine", "Chest", "Neck", "LUpperArm", "LForearm", "LHand", "RUpperArm", "RForearm", "RHand")


def _slerp(a, b, t):
    d = float(np.dot(a, b))
    if d < 0:
        b, d = -b, -d
    if d > .9995:
        q = a + t * (b - a)
        return q / np.linalg.norm(q)
    th = np.arccos(d)
    return (np.sin((1 - t) * th) * a + np.sin(t * th) * b) / np.sin(th)


class _Clip:
    """One animation's channels, sampled by time (linear / slerp; loops wrap)."""

    def __init__(self, j, binc, anim):
        self.j, self.anim = j, anim
        self.names = {i: n.get("name") for i, n in enumerate(j["nodes"])}
        self.ch = {}
        self.dur = 0.0
        for c in anim["channels"]:
            s = anim["samplers"][c["sampler"]]
            t = SF._acc(j, binc, s["input"]).astype(float).ravel()
            v = SF._acc(j, binc, s["output"]).astype(float)
            acc = j["accessors"][s["output"]]
            if acc.get("normalized") and acc["componentType"] == 5122:
                v = np.maximum(v / 32767.0, -1.0) if np.abs(v).max() > 1.5 else v
            self.ch[(self.names[c["target"]["node"]], c["target"]["path"])] = (t, v)
            self.dur = max(self.dur, float(t[-1]))

    def sample(self, bone, path, t):
        k = self.ch.get((bone, path))
        if k is None:
            return None
        ts, vs = k
        if len(ts) == 1 or t <= ts[0]:
            return vs[0].copy()
        if t >= ts[-1]:
            return vs[-1].copy()
        i = int(np.searchsorted(ts, t)) - 1
        u = (t - ts[i]) / max(ts[i + 1] - ts[i], 1e-9)
        if path == "rotation":
            return _slerp(vs[i], vs[i + 1], u)
        return vs[i] + u * (vs[i + 1] - vs[i])


def _quat_mat(q):
    x, y, z, w = q
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                     [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])


def foot_forward(j, clip, t, side="L"):
    """How far the foot is in front of the hips (m, along the clip's travel, +Z) at time t (FK, rest translations)."""
    par = SF._parents(j)
    idx = {n.get("name"): i for i, n in enumerate(j["nodes"]) if n.get("name")}

    def world(i):
        n = j["nodes"][i]
        tr = clip.sample(n["name"], "translation", t)
        tr = np.array(n.get("translation", [0, 0, 0]), float) if tr is None else tr
        q = clip.sample(n["name"], "rotation", t)
        q = np.array(n.get("rotation", [0, 0, 0, 1]), float) if q is None else q
        M = np.eye(4)
        M[:3, :3] = _quat_mat(q / np.linalg.norm(q))
        M[:3, 3] = tr
        return world(par[i]) @ M if i in par else M
    foot = world(idx[side + "Foot"])[:3, 3]
    hips = world(idx["Hips"])[:3, 3]
    return float(foot[2] - hips[2])


def heel_strike_time(j, clip, side="L", samples=64):
    """Time (s) in the loop at which the foot is furthest forward of the hips."""
    ts = np.linspace(0, clip.dur, samples, endpoint=False)
    f = [foot_forward(j, clip, t, side) for t in ts]
    return float(ts[int(np.argmax(f))])


def _append(j, binc, data, ctype, typ, normalized=False, minmax=False):
    while len(binc) % 4:
        binc.append(0)
    off = len(binc)
    raw = np.ascontiguousarray(data).tobytes()
    binc.extend(raw)
    j["bufferViews"].append({"buffer": 0, "byteOffset": off, "byteLength": len(raw)})
    acc = {"bufferView": len(j["bufferViews"]) - 1, "componentType": ctype, "count": int(len(data)), "type": typ}
    if normalized:
        acc["normalized"] = True
    if minmax:
        acc["min"] = [float(np.min(data))]
        acc["max"] = [float(np.max(data))]
    j["accessors"].append(acc)
    return len(j["accessors"]) - 1


def transplant_upper(path, pairs, bones=UPPER_BONES, fps=30.0, log=print, out=None):
    """For each {target clip: donor clip}, replace the target's rotation tracks of `bones` with the donor's,
    phase-locked by heel strike.  In place (or to `out`).  -> {target: (target strike t, donor strike t)}"""
    j, binc = SF.read_glb(path)
    anims = {a.get("name"): a for a in j.get("animations", [])}
    idx = {n.get("name"): i for i, n in enumerate(j["nodes"]) if n.get("name")}
    report = {}
    for tgt, don in pairs.items():
        if tgt not in anims or don not in anims:
            log("transplant: skip %s <- %s (missing)" % (tgt, don))
            continue
        if anims[tgt].get("extras", {}).get("upper_body_from") == don:
            report[tgt] = tuple(anims[tgt]["extras"]["strike_times"])
            continue                       # already done: idempotent, and the file does not grow
        ct, cd = _Clip(j, binc, anims[tgt]), _Clip(j, binc, anims[don])
        t0, d0 = heel_strike_time(j, ct), heel_strike_time(j, cd)
        n = max(2, int(round(ct.dur * fps)) + 1)
        times = np.linspace(0.0, ct.dur, n).astype(np.float32)
        a = anims[tgt]
        tin = _append(j, binc, times, 5126, "SCALAR", minmax=True)
        for b in bones:
            if b not in idx:
                continue
            q = []
            for t in times:
                ph = ((t - t0) / ct.dur) % 1.0
                td = (d0 + ph * cd.dur) % cd.dur
                v = cd.sample(b, "rotation", td)
                v = np.array(j["nodes"][idx[b]].get("rotation", [0, 0, 0, 1]), float) if v is None else v
                v = v / np.linalg.norm(v)
                if q and np.dot(q[-1], v) < 0:
                    v = -v
                q.append(v)
            q = np.clip(np.round(np.array(q) * 32767.0), -32767, 32767).astype(np.int16)
            tout = _append(j, binc, q, 5122, "VEC4", normalized=True)
            a["samplers"].append({"input": tin, "output": tout, "interpolation": "LINEAR"})
            si = len(a["samplers"]) - 1
            a["channels"] = [c for c in a["channels"] if not (c["target"].get("node") == idx[b] and c["target"]["path"] == "rotation")]
            a["channels"].append({"sampler": si, "target": {"node": idx[b], "path": "rotation"}})
        # drop samplers no channel uses any more (keeps indices consistent)
        used = sorted({c["sampler"] for c in a["channels"]})
        remap = {o: k for k, o in enumerate(used)}
        a["samplers"] = [a["samplers"][o] for o in used]
        for c in a["channels"]:
            c["sampler"] = remap[c["sampler"]]
        report[tgt] = (t0, d0)
        a.setdefault("extras", {}).update({"upper_body_from": don, "strike_times": [t0, d0]})
    j["buffers"][0]["byteLength"] = len(binc)
    SF.write_glb(out or path, j, binc)
    if log:
        log("transplant: %d loops given a mocap upper body (%s)" % (len(report), ", ".join("%s<-%s" % kv for kv in pairs.items())))
    return report


def transplant_upper_rig_json(path, pairs, bones=UPPER_BONES, log=print):
    """The same on a flat rig JSON (clips[name] = {fps, frames, loop, bones{bone: {r: flat xyzw}}}); the strike
    times come from the GLB: pairs = {target: (donor, t0, d0)} (transplant_upper's report)."""
    import json
    d = json.load(open(path))
    n = 0
    for tgt, (don, t0, d0) in pairs.items():
        ct, cd = d["clips"].get(tgt), d["clips"].get(don)
        if not ct or not cd:
            continue
        for b in bones:
            bt, bd = ct.get("bones", {}).get(b), cd.get("bones", {}).get(b)
            if not bd or "r" not in bd:
                continue
            rd = np.array(bd["r"], float).reshape(-1, 4)
            nt = len(np.array((bt or {}).get("r", bd["r"]), float).reshape(-1, 4))
            fps_t, fps_d = float(ct.get("fps", 30.0)), float(cd.get("fps", 30.0))
            dt_, dd_ = nt / fps_t, len(rd) / fps_d
            out = []
            for k in range(nt):
                t = k / fps_t
                ph = ((t - t0) / dt_) % 1.0
                td = ((d0 + ph * dd_) % dd_) * fps_d
                i = int(td) % len(rd)
                u = td - int(td)
                out.append(_slerp(rd[i], rd[(i + 1) % len(rd)], u))
            ct.setdefault("bones", {}).setdefault(b, {})["r"] = [round(float(x), 4) for x in np.array(out).ravel()]
            n += 1
    with open(path, "w") as f:
        json.dump(d, f, separators=(",", ":"))
    if log:
        log("transplant: rig json - %d tracks" % n)
    return n


# --------------------------------------------------------------------------------------------------------------
# Elbow / shoulder coupling (#758, 13 Dec: "arms stuck out in front").  Measured on the clips: in Sprite Forge's
# procedural run cycles the elbow opened exactly as the upper arm swung forward (correlation -1.00), so the forearm
# held level, pointing ahead, the whole stride (its world pitch moved 6-32 deg).  In every motion-captured run the
# elbow closes as the arm comes forward (correlation +0.9): the hand rises to the chest in front and drops by the
# hip behind - the forearm sweeps 80-110 deg.  couple_elbows rebuilds a loop's forearm keys that way.
# --------------------------------------------------------------------------------------------------------------

ELBOW_STYLE = {   # preferred speed (m/s) -> (mean elbow flexion deg, flexion per deg of upper-arm pitch)
    # 13 Dec (owner: footballers don't run like sprinters): measured on eFootball 27 / FC 25 replay close-ups,
    # a footballer's elbow stays fairly open (50-80 deg) and the hand low, not a sprinter's 90-110 deg pump
    5.0: (72.0, .30),
    3.5: (66.0, .28),
    2.0: (60.0, .22),
    0.0: (60.0, .18),
}


def elbow_style(speed):
    for s in sorted(ELBOW_STYLE, reverse=True):
        if speed >= s:
            return ELBOW_STYLE[s]
    return ELBOW_STYLE[0.0]


def _rot_x(deg):
    a = np.radians(deg) / 2
    return np.array([np.sin(a), 0.0, 0.0, np.cos(a)])


def couple_elbows(path, speeds, fps=30.0, log=print, out=None):
    """For each {clip: preferred speed}, write new forearm keys: elbow flexion = mean + k * (upper-arm forward
    pitch - its mean), a pure hinge (forward bend).  Idempotent (rewrites its own keys in place on a re-run)."""
    j, binc = SF.read_glb(path)
    idx = {n.get("name"): i for i, n in enumerate(j["nodes"]) if n.get("name")}
    par = SF._parents(j)
    done = {}
    for a in j.get("animations", []):
        nm = a.get("name")
        if nm not in speeds:
            continue
        clip = _Clip(j, binc, a)
        mean_e, k = elbow_style(speeds[nm])
        n = max(2, int(round(clip.dur * fps)) + 1)
        times = np.linspace(0.0, clip.dur, n).astype(np.float32)
        mine = a.setdefault("extras", {}).get("elbow_keys", {})
        for s in ("L", "R"):
            ua, fa, hd = idx.get(s + "UpperArm"), idx.get(s + "Forearm"), idx.get(s + "Hand")
            if ua is None or fa is None or hd is None:
                continue
            fdir = np.array(j["nodes"][fa].get("translation", [0, -1, 0]), float)
            fdir /= np.linalg.norm(fdir)
            ch_ = j["nodes"][par[ua]]["name"] if ua in par else None
            pitch = []
            for t in times:
                q = clip.sample(s + "UpperArm", "rotation", float(t))
                q = np.array([0, 0, 0, 1.0]) if q is None else q / np.linalg.norm(q)
                d = _quat_mat(q) @ fdir
                pitch.append(np.degrees(np.arctan2(d[2], -d[1])))
            pitch = np.array(pitch)
            flex = np.clip(mean_e + k * (pitch - pitch.mean()), 30.0, 140.0)
            q = np.array([_rot_x(-e) for e in flex])
            enc = np.clip(np.round(q * 32767.0), -32767, 32767).astype(np.int16)
            key = s
            if key in mine and j["accessors"][mine[key][1]]["count"] == n:
                tin, tout = mine[key]
                a_in, a_out = j["accessors"][tin], j["accessors"][tout]
                off = j["bufferViews"][a_out["bufferView"]].get("byteOffset", 0)
                binc[off:off + enc.nbytes] = enc.tobytes()
                offi = j["bufferViews"][a_in["bufferView"]].get("byteOffset", 0)
                binc[offi:offi + times.nbytes] = times.tobytes()
            else:
                tin = _append(j, binc, times, 5126, "SCALAR", minmax=True)
                tout = _append(j, binc, enc, 5122, "VEC4", normalized=True)
                a["samplers"].append({"input": tin, "output": tout, "interpolation": "LINEAR"})
                si = len(a["samplers"]) - 1
                a["channels"] = [c for c in a["channels"] if not (c["target"].get("node") == fa and c["target"]["path"] == "rotation")]
                a["channels"].append({"sampler": si, "target": {"node": fa, "path": "rotation"}})
                mine[key] = [tin, tout]
            _ = ch_
        a["extras"]["elbow_keys"] = mine
        used = sorted({c["sampler"] for c in a["channels"]})
        remap = {o: i for i, o in enumerate(used)}
        a["samplers"] = [a["samplers"][o] for o in used]
        for c in a["channels"]:
            c["sampler"] = remap[c["sampler"]]
        done[nm] = (mean_e, k)
    j["buffers"][0]["byteLength"] = len(binc)
    SF.write_glb(out or path, j, binc)
    if log:
        log("transplant: %d loops' elbows coupled to the shoulder swing" % len(done))
    return done


def couple_elbows_rig_json(path, speeds, bone_dirs, log=print):
    """The same on a flat rig JSON; bone_dirs: {'LUpperArm': rest dir of the upper arm, ...}."""
    import json
    d = json.load(open(path))
    n = 0
    for name, c in d.get("clips", {}).items():
        if name not in speeds:
            continue
        mean_e, k = elbow_style(speeds[name])
        for s in ("L", "R"):
            b = c.get("bones", {})
            if s + "UpperArm" not in b or "r" not in b[s + "UpperArm"]:
                continue
            qa = np.array(b[s + "UpperArm"]["r"], float).reshape(-1, 4)
            fdir = np.asarray(bone_dirs[s + "UpperArm"], float)
            pitch = np.array([np.degrees(np.arctan2((_quat_mat(q / np.linalg.norm(q)) @ fdir)[2], -(_quat_mat(q / np.linalg.norm(q)) @ fdir)[1])) for q in qa])
            flex = np.clip(mean_e + k * (pitch - pitch.mean()), 30.0, 140.0)
            b.setdefault(s + "Forearm", {})["r"] = [round(float(x), 4) for x in np.array([_rot_x(-e) for e in flex]).ravel()]
            n += 1
    with open(path, "w") as f:
        json.dump(d, f, separators=(",", ":"))
    if log:
        log("transplant: rig json - %d forearm tracks coupled" % n)
    return n


# --------------------------------------------------------------------------------------------------------------
# Trunk motion (#758, 13 Dec: "The players look a bit too stiff").  Measured over a stride: the procedural run
# cycles turned the shoulder line 5 deg and the pelvis 3 deg, held the trunk lean constant and the pelvis level
# (0.4 deg); motion-captured runs turn the shoulders 17-29 deg and the pelvis 7-10 deg, drop the pelvis 7-13 deg
# on the swing side and rock the lean 4 deg twice a stride.  liven_trunk adds that to a loop, phase-locked to
# its left heel strike (pelvis turns with the forward leg, shoulders the other way, pelvis drops on the swing side
# in early stance, the trunk leans in at each mid-stance), and turns the thighs back so the legs - stride, foot
# plants - stay exactly where they were.
# --------------------------------------------------------------------------------------------------------------

TRUNK_STYLE = {   # speed -> (pelvis yaw, shoulder counter-turn, pelvic drop, lean rock) amplitudes, deg
    5.0: (3.5, 6.5, 4.5, 1.6),
    3.5: (3.2, 6.0, 4.0, 1.4),
    2.0: (3.0, 5.5, 3.5, 1.2),
    0.0: (2.5, 4.0, 2.5, .8),
}


# 13 Dec (owner: footballers "don't run as stiff as that"): the motion-captured running loops vary - some already
# turn the shoulders against the hips and drop the pelvis like a footballer, a third are square and upright.  Each
# loop gets only what it is short of these (whole-cycle range, deg): shoulder line against the hip line, and pelvic
# roll (hip line tilt).  Measured from the clip's own world pose before anything is added (see Arena's clamp_ankles).
TRUNK_TARGET = {   # speed -> (shoulder-vs-hip turn range, pelvic roll range)
    5.0: (26.0, 6.0),
    3.5: (24.0, 5.5),
    0.0: (22.0, 5.0),
}


def trunk_gains(speed, turn_range, roll_range):
    """(turn gain, drop gain) in [0, 1]: the share of trunk_style's motion a loop needs to reach TRUNK_TARGET.
    trunk_style adds a shoulder-vs-hip range of about 2*(2*yaw + turn) and a roll range of 2*drop."""
    tt, rt = next(TRUNK_TARGET[s] for s in sorted(TRUNK_TARGET, reverse=True) if speed >= s)
    yaw, turn, drop, _ = trunk_style(speed)
    gt = (tt - turn_range) / (2.0 * (2 * yaw + turn))
    gd = (rt - roll_range) / (2.0 * drop)
    return (float(min(1.0, max(0.0, gt))), float(min(1.0, max(0.0, gd))))


def _roll_signal(quats):
    """Tilt (deg) of each Hips rotation's X axis (the hip line) out of the horizontal."""
    out = []
    for q in quats:
        q = np.asarray(q, float); q = q / np.linalg.norm(q)
        x, y, z, w = q
        vx, vy, vz = 1 - 2 * (y * y + z * z), 2 * (x * y + w * z), 2 * (x * z - w * y)
        out.append(np.degrees(np.arctan2(vy, np.hypot(vx, vz))))
    return np.array(out)


def drop_phase(hips_orig, t0, dur, times):
    """Phase shift (rad) for the added pelvic drop so it reinforces the clip's own roll instead of cancelling it
    (motion-captured loops roll their pelvis with their own timing).  0 when the clip has no roll to speak of."""
    times = np.asarray(times, float)
    own = _roll_signal(hips_orig)
    ph = 2 * np.pi * (((times - t0) / dur) % 1.0)
    add = _roll_signal([_qmul(np.asarray(q, float), _q_axis([0, 0, 1], -np.sin(p + np.pi / 4))) for q, p in zip(hips_orig, ph)]) - own
    e = np.exp(-2j * np.pi * times / dur)
    fo, fa = np.sum((own - own.mean()) * e), np.sum((add - add.mean()) * e)
    if abs(fo) < .25 * len(times) or abs(fa) < 1e-6:
        return 0.0
    return float(np.angle(fa) - np.angle(fo))


def _scaled_style(speed, gain):
    yaw, turn, drop, rock = trunk_style(speed)
    if gain is None:
        return yaw, turn, drop, rock
    gt, gd = gain[0], gain[1]
    # a captured loop keeps its own pelvis yaw (the gait search reads the hips' turn as the body's turning rate):
    # the whole counter-turn it is short of goes into the shoulders
    return 0.0, (2 * yaw + turn) * gt, drop * gd, rock * gt


def trunk_style(speed):
    for s in sorted(TRUNK_STYLE, reverse=True):
        if speed >= s:
            return TRUNK_STYLE[s]
    return TRUNK_STYLE[0.0]


def _q_axis(axis, deg):
    a = np.radians(deg) / 2
    v = np.asarray(axis, float) * np.sin(a)
    return np.array([v[0], v[1], v[2], np.cos(a)])


def _qmul(a, b):
    ax, ay, az, aw = a
    bx, by, bz, bw = b
    return np.array([aw * bx + ax * bw + ay * bz - az * by, aw * by - ax * bz + ay * bw + az * bx,
                     aw * bz + ax * by - ay * bx + az * bw, aw * bw - ax * bx - ay * by - az * bz])


def _qinv(q):
    return np.array([-q[0], -q[1], -q[2], q[3]])


def _write_track(j, binc, a, node, times, quats, key, mine):
    """Replace node's rotation channel in animation a with these keys (int16), in place if `mine[key]` already
    holds accessors of the right size (re-runs leave the file the same size)."""
    q = np.array(quats, float)
    for i in range(1, len(q)):
        if np.dot(q[i], q[i - 1]) < 0:
            q[i] = -q[i]
    enc = np.clip(np.round(q * 32767.0), -32767, 32767).astype(np.int16)
    if key in mine and j["accessors"][mine[key][1]]["count"] == len(times):
        tin, tout = mine[key]
        off = j["bufferViews"][j["accessors"][tout]["bufferView"]].get("byteOffset", 0)
        binc[off:off + enc.nbytes] = enc.tobytes()
        offi = j["bufferViews"][j["accessors"][tin]["bufferView"]].get("byteOffset", 0)
        binc[offi:offi + times.nbytes] = times.tobytes()
        return
    tin = _append(j, binc, times, 5126, "SCALAR", minmax=True)
    tout = _append(j, binc, enc, 5122, "VEC4", normalized=True)
    a["samplers"].append({"input": tin, "output": tout, "interpolation": "LINEAR"})
    si = len(a["samplers"]) - 1
    a["channels"] = [c for c in a["channels"] if not (c["target"].get("node") == node and c["target"]["path"] == "rotation")]
    a["channels"].append({"sampler": si, "target": {"node": node, "path": "rotation"}})
    mine[key] = [tin, tout]


def _prune(a):
    used = sorted({c["sampler"] for c in a["channels"]})
    remap = {o: i for i, o in enumerate(used)}
    a["samplers"] = [a["samplers"][o] for o in used]
    for c in a["channels"]:
        c["sampler"] = remap[c["sampler"]]


def liven_trunk(path, speeds, fps=30.0, log=print, out=None, gains=None):
    """Add pelvis turn and drop, shoulder counter-turn and lean rock to each {clip: speed} loop (see above).
    gains: optional {clip: (turn gain, drop gain)} (trunk_gains) - a loop given one gets only that share; the
    first gain given is kept in extras["trunk_gain"], so re-running (on the livened clip) does not re-measure.
    Idempotent: the motion is added to the clip's original trunk keys, which are kept in extras."""
    j, binc = SF.read_glb(path)
    idx = {n.get("name"): i for i, n in enumerate(j["nodes"]) if n.get("name")}
    done = {}
    for a in j.get("animations", []):
        nm = a.get("name")
        if nm not in speeds:
            continue
        ex = a.setdefault("extras", {})
        clip = _Clip(j, binc, a)
        n = max(2, int(round(clip.dur * fps)) + 1)
        times = np.linspace(0.0, clip.dur, n).astype(np.float32)
        orig = ex.get("trunk_orig")
        if orig is None:                      # first run: keep the clip's own trunk and thigh keys
            orig = {}
            for b in ("Hips", "Spine", "Chest", "LThigh", "RThigh"):
                orig[b] = [[float(x) for x in (clip.sample(b, "rotation", float(t)) if clip.sample(b, "rotation", float(t)) is not None
                                               else j["nodes"][idx[b]].get("rotation", [0, 0, 0, 1]))] for t in times]
            orig["t0"] = heel_strike_time(j, clip)
            ex["trunk_orig"] = orig
        t0 = orig["t0"]
        gain = ex.get("trunk_gain")
        if gain is None and gains and nm in gains:
            g = [float(x) for x in gains[nm]][:2]
            g.append(drop_phase(orig["Hips"], t0, clip.dur, times))
            gain = ex["trunk_gain"] = g
        yaw, turn, drop, rock = _scaled_style(speeds[nm], gain)
        psi = gain[2] if gain is not None and len(gain) > 2 else 0.0
        mine = ex.get("trunk_keys", {})
        tracks = {b: [] for b in ("Hips", "Spine", "Chest", "LThigh", "RThigh")}
        for i, t in enumerate(times):
            ph = 2 * np.pi * (((t - t0) / clip.dur) % 1.0)
            # pelvis: left side forward at left heel strike (+yaw turns the right side back); right side drops in
            # early left stance (-roll), and the mirror half a stride later
            dh = _qmul(_q_axis([0, 1, 0], yaw * np.cos(ph)), _q_axis([0, 0, 1], -drop * np.sin(ph + np.pi / 4 - psi)))
            # shoulders the other way, split over spine and chest; the trunk leans in at each mid-stance
            ds = _qmul(_q_axis([0, 1, 0], -(yaw + turn) * .4 * np.cos(ph)), _q_axis([1, 0, 0], rock * np.cos(2 * ph - .6)))
            dc = _q_axis([0, 1, 0], -(yaw + turn) * .6 * np.cos(ph))
            o = {b: np.array(orig[b][i], float) for b in tracks}
            tracks["Hips"].append(_qmul(o["Hips"], dh))
            hinv = _qinv(dh)
            tracks["Spine"].append(_qmul(_qmul(hinv, ds), o["Spine"]))
            tracks["Chest"].append(_qmul(dc, o["Chest"]))
            tracks["LThigh"].append(_qmul(hinv, o["LThigh"]))
            tracks["RThigh"].append(_qmul(hinv, o["RThigh"]))
        for b, qs in tracks.items():
            _write_track(j, binc, a, idx[b], times, [q / np.linalg.norm(q) for q in qs], b, mine)
        ex["trunk_keys"] = mine
        _prune(a)
        done[nm] = (yaw, turn, drop, rock)
    j["buffers"][0]["byteLength"] = len(binc)
    SF.write_glb(out or path, j, binc)
    if log:
        log("transplant: %d loops' trunk livened (pelvis turn/drop, shoulder counter-turn, lean rock)" % len(done))
    return done


def liven_trunk_rig_json(path, speeds, strikes, log=print, gains=None):
    """liven_trunk on a flat rig JSON; strikes: {clip: left heel strike time (s)} and gains: {clip: (turn, drop)}
    from the GLB (its extras)."""
    import json
    d = json.load(open(path))
    n = 0
    for name, c in d.get("clips", {}).items():
        if name not in speeds or name not in strikes:
            continue
        b = c.get("bones", {})
        if any(k not in b or "r" not in b[k] for k in ("Hips", "Spine", "Chest", "LThigh", "RThigh")):
            continue
        orig = d.setdefault("trunk_orig", {}).setdefault(name, {k: list(b[k]["r"]) for k in ("Hips", "Spine", "Chest", "LThigh", "RThigh")})
        fps = float(c.get("fps", 30.0))
        gain = (gains or {}).get(name)
        yaw, turn, drop, rock = _scaled_style(speeds[name], gain)
        psi = gain[2] if gain is not None and len(gain) > 2 else 0.0
        Q = {k: np.array(v, float).reshape(-1, 4) for k, v in orig.items()}
        nk = len(Q["Hips"])
        dur = nk / fps
        out = {k: [] for k in Q}
        for i in range(nk):
            ph = 2 * np.pi * (((i / fps - strikes[name]) / dur) % 1.0)
            dh = _qmul(_q_axis([0, 1, 0], yaw * np.cos(ph)), _q_axis([0, 0, 1], -drop * np.sin(ph + np.pi / 4 - psi)))
            ds = _qmul(_q_axis([0, 1, 0], -(yaw + turn) * .4 * np.cos(ph)), _q_axis([1, 0, 0], rock * np.cos(2 * ph - .6)))
            dc = _q_axis([0, 1, 0], -(yaw + turn) * .6 * np.cos(ph))
            hinv = _qinv(dh)
            i_ = min(i, len(Q["Spine"]) - 1)
            out["Hips"].append(_qmul(Q["Hips"][i], dh))
            out["Spine"].append(_qmul(_qmul(hinv, ds), Q["Spine"][i_]))
            out["Chest"].append(_qmul(dc, Q["Chest"][min(i, len(Q["Chest"]) - 1)]))
            out["LThigh"].append(_qmul(hinv, Q["LThigh"][min(i, len(Q["LThigh"]) - 1)]))
            out["RThigh"].append(_qmul(hinv, Q["RThigh"][min(i, len(Q["RThigh"]) - 1)]))
        for k, qs in out.items():
            b[k]["r"] = [round(float(x), 4) for x in np.array([q / np.linalg.norm(q) for q in qs]).ravel()]
        n += 1
    with open(path, "w") as f:
        json.dump(d, f, separators=(",", ":"))
    if log:
        log("transplant: rig json - %d loops' trunk livened" % n)
    return n
