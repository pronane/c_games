"""Anatomical joint limits on a GLB's clips (v11.53).

Video-pose sources (broadcast tracking, stock footage) see no toes: the foot follows the shin, and the ankle
reaches 80-130 degrees of plantar flexion in a jog - a ballet point that reads as a deformed foot at broadcast
distance (Arena FC, owner 6 Dec 2026). Studio mocap stays within about 40 degrees.

`clamp_rotations(glb, limits)` clamps each listed node's local rotation, per key, in place: the rotation as
intrinsic XYZ Euler angles relative to the node's rest rotation, each axis to its (lo, hi) degrees. Positions are
untouched (the ankle stays where the clip put it, so foot plants and motion features do not move); only the
foot's own orientation changes.

    from sforge import jointlimits as JL
    JL.clamp_rotations("player.glb", JL.ANKLE_LIMITS)
"""
from __future__ import annotations

import json
import os
import struct

import numpy as np

# degrees about the foot's own axes (MakeHuman / Arena rig: X across the ankle, toes along +Z).
# Negative X points the toes down (plantar flexion). A run reaches ~30 down / 20 up; an instep kick ~55 down.
ANKLE_LIMITS = {
    "LFoot": {"x": (-55.0, 25.0), "y": (-25.0, 25.0), "z": (-20.0, 20.0)},
    "RFoot": {"x": (-55.0, 25.0), "y": (-25.0, 25.0), "z": (-20.0, 20.0)},
}
# locomotion and everything that is not a strike of the ball: a running stride points the toes ~30 degrees down
ANKLE_LIMITS_GAIT = {k: dict(v, x=(-35.0, 25.0)) for k, v in ANKLE_LIMITS.items()}
STRIKE_WORDS = ("shot", "shoot", "kick", "pass", "cross", "volley", "lofted", "clearance", "strike", "chip", "bicycle",
                "trivela", "rabona", "scorpion", "toe_lift", "rainbow", "punt", "through_ball", "flick", "dive")


def is_strike(clip):
    """a clip whose foot may point like an instep kick (ANKLE_LIMITS); the rest take ANKLE_LIMITS_GAIT"""
    return any(w in clip for w in STRIKE_WORDS)


def _chunks(data):
    ln = struct.unpack_from("<I", data, 8)[0]
    o, js, bin_off, bin_len = 12, None, None, 0
    while o < ln:
        cl, ct = struct.unpack_from("<II", data, o)
        if ct == 0x4E4F534A:
            js = json.loads(data[o + 8:o + 8 + cl].decode("utf-8").rstrip(" \0"))
        elif ct == 0x004E4942:
            bin_off, bin_len = o + 8, cl
        o += 8 + cl
    return js, bin_off


def _quat_to_mat(q):
    x, y, z, w = q.T
    return np.stack([
        np.stack([1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)], -1),
        np.stack([2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)], -1),
        np.stack([2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)], -1)], -2)


def clamp_quats(q, rest, lim):
    """q (N, 4) xyzw local rotations -> clamped, relative to rest (4,) xyzw. -> (new q, max correction deg)"""
    from scipy.spatial.transform import Rotation as R
    r0 = R.from_quat(rest)
    rel = r0.inv() * R.from_quat(q)
    e = rel.as_euler("xyz", degrees=True)
    e2 = e.copy()
    for k, ax in enumerate("xyz"):
        if ax in lim:
            e2[:, k] = np.clip(e[:, k], *lim[ax])
    out = (r0 * R.from_euler("xyz", e2, degrees=True)).as_quat()
    out *= np.sign((out * q).sum(1, keepdims=True) + 1e-12)          # keep each key's hemisphere: no flips between keys
    corr = np.degrees((R.from_quat(out).inv() * R.from_quat(q)).magnitude())
    return out.astype(np.float32), float(corr.max()) if len(corr) else 0.0


def clamp_rotations(path, limits=ANKLE_LIMITS, log=print, only=None):
    """Clamp every animation's rotation keys of the named nodes, in place. -> {clip: max correction in degrees}
    for the clips that changed. `only`: a predicate on the clip name."""
    data = bytearray(open(path, "rb").read())
    j, bo = _chunks(bytes(data))
    names = {i: n.get("name") for i, n in enumerate(j["nodes"])}
    done, report = set(), {}
    for a in j.get("animations", []):
        if only is not None and not only(a.get("name", "")):
            continue
        for ch in a["channels"]:
            nd = ch["target"].get("node")
            if ch["target"]["path"] != "rotation" or names.get(nd) not in limits:
                continue
            acc_i = a["samplers"][ch["sampler"]]["output"]
            acc = j["accessors"][acc_i]
            short = acc["componentType"] == 5122 and acc.get("normalized")     # 16-bit keys (sforge.clipsplit, #557)
            if acc["componentType"] != 5126 and not short:
                raise ValueError("jointlimits: %s rotation keys are not float or normalised short" % a.get("name"))
            if acc_i in done:
                continue
            bv = j["bufferViews"][acc["bufferView"]]
            off = bo + bv.get("byteOffset", 0) + acc.get("byteOffset", 0)
            size = 8 if short else 16
            stride = bv.get("byteStride", size)
            if stride != size:
                raise ValueError("jointlimits: strided rotation keys")
            raw = bytes(data[off:off + size * acc["count"]])
            if short:
                q = np.maximum(np.frombuffer(raw, np.int16).reshape(-1, 4).astype(np.float64) / 32767.0, -1.0)
            else:
                q = np.frombuffer(raw, np.float32).reshape(-1, 4).astype(np.float64)
            rest = np.array(j["nodes"][nd].get("rotation", [0, 0, 0, 1]), float)
            q2, corr = clamp_quats(q, rest, limits[names[nd]])
            if corr > 1e-3:
                if short:
                    q2 = np.asarray(q2, np.float64)
                    q2 = q2 / np.linalg.norm(q2, axis=1, keepdims=True)
                    enc = np.clip(np.round(q2 * 32767.0), -32767, 32767).astype(np.int16).tobytes()
                else:
                    enc = np.asarray(q2, np.float32).tobytes()
                data[off:off + size * acc["count"]] = enc
                report[a.get("name", "?")] = max(report.get(a.get("name", "?"), 0.0), corr)
            done.add(acc_i)
    open(path, "wb").write(bytes(data))
    if log:
        log("jointlimits: %d of %d clips clamped (%s), largest correction %.0f deg" % (
            len(report), len(j.get("animations", [])), ", ".join(sorted(limits)), max(report.values(), default=0)))
    return report


def damp_vertical(path, node="Hips", max_range=0.10, loops_only=True, log=print, only=None):
    """Video-pose capture exaggerates the body's rise and fall (a single camera cannot separate depth from
    height): running loops lifted from match video bounced the hips 14-22 cm a stride where studio mocap runners
    move 8-10 cm.  Scales each clip's `node` translation height about its mean so the range is at most
    `max_range` metres, in place.  Only float translation keys; `only` is a predicate on the clip name.
    -> {clip: (old range, new range)}"""
    data = bytearray(open(path, "rb").read())
    j, bo = _chunks(bytes(data))
    names = {i: n.get("name") for i, n in enumerate(j["nodes"])}
    done, report = set(), {}
    for a in j.get("animations", []):
        nm = a.get("name", "")
        if only is not None and not only(nm):
            continue
        for ch in a["channels"]:
            nd = ch["target"].get("node")
            if ch["target"]["path"] != "translation" or names.get(nd) != node:
                continue
            acc_i = a["samplers"][ch["sampler"]]["output"]
            acc = j["accessors"][acc_i]
            if acc["componentType"] != 5126 or acc_i in done:
                continue
            bv = j["bufferViews"][acc["bufferView"]]
            off = bo + bv.get("byteOffset", 0) + acc.get("byteOffset", 0)
            if bv.get("byteStride", 12) != 12:
                continue
            v = np.frombuffer(bytes(data[off:off + 12 * acc["count"]]), np.float32).reshape(-1, 3).astype(np.float64)
            y = v[:, 1]
            rng = float(y.max() - y.min()) if len(y) else 0.0
            if rng > max_range:
                mean = float(y.mean())
                v[:, 1] = mean + (y - mean) * (max_range / rng)
                data[off:off + 12 * acc["count"]] = np.asarray(v, np.float32).tobytes()
                report[nm] = (rng, max_range)
            done.add(acc_i)
    open(path, "wb").write(bytes(data))
    if log:
        log("jointlimits: %d of %d clips' %s height range damped to %.2f m (largest was %.2f)" % (
            len(report), len(j.get("animations", [])), node, max_range, max((r[0] for r in report.values()), default=0)))
    return report


def _smooth_periodic(y, harmonics):
    """Keep a loop's height curve up to `harmonics` cycles per loop (a two-step stride: 2 = one rise and fall
    per step).  The last key of a closed loop repeats the first and is restored after."""
    y = np.asarray(y, np.float64)
    closed = len(y) > 2 and abs(y[-1] - y[0]) < 1e-4
    core = y[:-1] if closed else y
    if len(core) < 2 * harmonics + 2:
        return y
    f = np.fft.rfft(core)
    f[harmonics + 1:] = 0
    out = np.fft.irfft(f, len(core))
    return np.append(out, out[0]) if closed else out


def smooth_vertical(path, node="Hips", harmonics=4, log=print, only=None):
    """A hand-built running cycle's height came from grounding the lower foot, so it fell in a V at each foot
    change: a jolt, not a rise and fall - 12 Dec, the head jerked 8+ cm between 50 ms samples in 6% of running
    (owner: "the head bobs up and down ... completely unnatural").  Keeps each loop's `node` height up to
    `harmonics` cycles per loop (4 = the step and its first overtone), in place.  -> clips smoothed"""
    data = bytearray(open(path, "rb").read())
    j, bo = _chunks(bytes(data))
    names = {i: n.get("name") for i, n in enumerate(j["nodes"])}
    done, n = set(), 0
    for a in j.get("animations", []):
        nm = a.get("name", "")
        if only is not None and not only(nm):
            continue
        for ch in a["channels"]:
            if ch["target"]["path"] != "translation" or names.get(ch["target"].get("node")) != node:
                continue
            acc_i = a["samplers"][ch["sampler"]]["output"]
            acc = j["accessors"][acc_i]
            if acc["componentType"] != 5126 or acc_i in done:
                continue
            bv = j["bufferViews"][acc["bufferView"]]
            if bv.get("byteStride", 12) != 12:
                continue
            off = bo + bv.get("byteOffset", 0) + acc.get("byteOffset", 0)
            v = np.frombuffer(bytes(data[off:off + 12 * acc["count"]]), np.float32).reshape(-1, 3).astype(np.float64)
            v[:, 1] = _smooth_periodic(v[:, 1], harmonics)
            data[off:off + 12 * acc["count"]] = np.asarray(v, np.float32).tobytes()
            done.add(acc_i); n += 1
    open(path, "wb").write(bytes(data))
    if log:
        log("jointlimits: %d clips' %s height smoothed to %d harmonics" % (n, node, harmonics))
    return n


def smooth_vertical_rig_json(path, node="Hips", harmonics=4, log=print, only=None):
    """smooth_vertical on a flat rig JSON (clips[name].bones[node].t = flat xyz keys)."""
    d = json.load(open(path))
    n = 0
    for name, c in d.get("clips", {}).items():
        if only is not None and not only(name):
            continue
        t = c.get("bones", {}).get(node, {}).get("t")
        if not t or len(t) < 6:
            continue
        v = np.asarray(t, float).reshape(-1, 3)
        v[:, 1] = _smooth_periodic(v[:, 1], harmonics)
        c["bones"][node]["t"] = [round(float(x), 5) for x in v.reshape(-1)]
        n += 1
    with open(path, "w") as f:
        json.dump(d, f, separators=(",", ":"))
    if log:
        log("jointlimits: %s - %d clips' %s height smoothed" % (os.path.basename(path), n, node))
    return n


def damp_vertical_rig_json(path, node="Hips", max_range=0.10, log=print, only=None):
    """damp_vertical on a flat rig JSON (clips[name].bones[node].t = flat xyz keys)."""
    d = json.load(open(path))
    n = 0
    for name, c in d.get("clips", {}).items():
        if only is not None and not only(name):
            continue
        t = c.get("bones", {}).get(node, {}).get("t")
        if not t or len(t) < 6:
            continue
        v = np.asarray(t, float).reshape(-1, 3)
        rng = float(v[:, 1].max() - v[:, 1].min())
        if rng > max_range:
            mean = float(v[:, 1].mean())
            v[:, 1] = mean + (v[:, 1] - mean) * (max_range / rng)
            c["bones"][node]["t"] = [round(float(x), 5) for x in v.reshape(-1)]
            n += 1
    with open(path, "w") as f:
        json.dump(d, f, separators=(",", ":"))
    if log:
        log("jointlimits: %s - %d clips' %s height damped to %.2f m" % (os.path.basename(path), n, node, max_range))
    return n


# ---------------------------------------------------------------------------------------------------------------
# Running arm swing.  Arena FC's running clips (hand-built and retargeted mocap alike) swung the upper arm only
# behind the body - from about straight down to 40-60 deg back - so with the elbow bent ~85 deg the forearm stuck
# out level in front while the elbow stayed tucked at the side (owner, 12 Dec: "arms outstretched at 90 degree
# angles and the elbows tucked into their side").  A runner's upper arm swings both ways about a point a little
# behind vertical: forward ~20-35 deg, back ~40-50 deg, more the faster he runs (Mann & Hagy 1980; Hinrichs 1987).
# ---------------------------------------------------------------------------------------------------------------
SWING_BONES = ("LUpperArm", "RUpperArm")


def _qmul(a, b):
    ax, ay, az, aw = a[..., 0], a[..., 1], a[..., 2], a[..., 3]
    bx, by, bz, bw = b[..., 0], b[..., 1], b[..., 2], b[..., 3]
    return np.stack([aw * bx + ax * bw + ay * bz - az * by, aw * by - ax * bz + ay * bw + az * bx,
                     aw * bz + ax * by - ay * bx + az * bw, aw * bw - ax * bx - ay * by - az * bz], -1)


def _qrot(q, v):
    return _quat_to_mat(np.asarray(q, float).reshape(-1, 4)) @ np.asarray(v, float)


def swing_pitch(q, bone_dir):
    """Forward pitch (deg) of a bone pointing along bone_dir (its rest direction, parent space) under each
    rotation key: + = in front of the joint (+Z, the clips' facing), - = behind."""
    d = _qrot(q, bone_dir)
    return np.degrees(np.arctan2(d[:, 2], -d[:, 1]))


def restyle_swing(q, bone_dir, mid_deg=-8.0, min_range_deg=0.0, max_range_deg=1e9):
    """Re-centre a loop's arm swing on mid_deg, widened to at least min_range_deg and narrowed to at most
    max_range_deg, changing only the forward/back pitch: each key is turned about the parent's side-to-side axis.
    -> (keys, (old fwd, old back), (new fwd, new back))"""
    q = np.asarray(q, float)
    p = swing_pitch(q, bone_dir)
    lo, hi = float(p.min()), float(p.max())
    mid, rng = (lo + hi) / 2, hi - lo
    k = min(max_range_deg / rng, max(1.0, min_range_deg / rng)) if rng > 1e-6 else 1.0
    want = mid_deg + (p - mid) * k
    delta = np.radians(want - p)
    rx = np.stack([-np.sin(delta / 2), np.zeros_like(delta), np.zeros_like(delta), np.cos(delta / 2)], -1)
    q2 = _qmul(rx, q)
    q2 /= np.linalg.norm(q2, axis=1, keepdims=True)
    q2 *= np.where((q2 * q).sum(1) < 0, -1.0, 1.0)[:, None]          # keep each key's hemisphere
    return q2, (hi, lo), (float(want.max()), float(want.min()))


def _swing_targets(speed):
    """(mid, min range, max range) of the upper-arm swing (deg, in the chest's frame) for a running loop at its
    preferred speed (m/s).

    13 Dec (owner: "footballers running or sprinting don't run like sprinters with arms up and down"): measured
    on the owner's eFootball 27 / FC 25 replay close-ups, a footballer's arms swing low and short - hands at the
    hips to the waist, never up at the chest - where a track sprinter's pump 70-90 deg.  So the swing is held to
    40-60 deg about a point a little behind vertical (it was widened to 50-80 on 12 Dec, a sprinter's)."""
    if speed >= 5.0:
        return -4.0, 45.0, 58.0
    if speed >= 3.5:
        return -5.0, 40.0, 50.0
    return -6.0, 32.0, 42.0


def restyle_running_arms(path, speeds, log=print):
    """restyle_swing on both upper arms of every clip in `speeds` ({clip: preferred speed m/s}), in place.
    -> {clip: ((old fwd, old back), (new fwd, new back))} for the left arm"""
    data = bytearray(open(path, "rb").read())
    j, bo = _chunks(bytes(data))
    names = {i: n.get("name") for i, n in enumerate(j["nodes"])}
    kids = {}
    for i, n in enumerate(j["nodes"]):
        for c in n.get("children", []):
            kids.setdefault(i, []).append(c)
    done, report = set(), {}
    for a in j.get("animations", []):
        nm = a.get("name", "")
        if nm not in speeds:
            continue
        mid, rng, rmax = _swing_targets(speeds[nm])
        for ch in a["channels"]:
            nd = ch["target"].get("node")
            if ch["target"]["path"] != "rotation" or names.get(nd) not in SWING_BONES:
                continue
            acc_i = a["samplers"][ch["sampler"]]["output"]
            if acc_i in done:
                continue
            acc = j["accessors"][acc_i]
            short = acc["componentType"] == 5122 and acc.get("normalized")
            bv = j["bufferViews"][acc["bufferView"]]
            off = bo + bv.get("byteOffset", 0) + acc.get("byteOffset", 0)
            size = 8 if short else 16
            raw = bytes(data[off:off + size * acc["count"]])
            q = (np.maximum(np.frombuffer(raw, np.int16).reshape(-1, 4) / 32767.0, -1.0) if short
                 else np.frombuffer(raw, np.float32).reshape(-1, 4)).astype(np.float64)
            child = next((c for c in kids.get(nd, []) if names.get(c, "").endswith("Forearm")), None)
            bone_dir = np.array(j["nodes"][child].get("translation", [0, -1, 0]), float) if child is not None else np.array([0, -1.0, 0])
            q2, old, new = restyle_swing(q, bone_dir / np.linalg.norm(bone_dir), mid, rng, rmax)
            enc = (np.clip(np.round(q2 * 32767.0), -32767, 32767).astype(np.int16).tobytes() if short
                   else np.asarray(q2, np.float32).tobytes())
            data[off:off + size * acc["count"]] = enc
            done.add(acc_i)
            if names.get(nd) == "LUpperArm":
                report[nm] = (old, new)
    open(path, "wb").write(bytes(data))
    if log:
        log("jointlimits: %d running loops' arm swing re-centred" % len(report))
    return report


def restyle_running_arms_rig_json(path, speeds, bone_dirs, log=print):
    """The same on a flat rig JSON (clips[name].bones[bone].r = flat xyzw keys); bone_dirs: {bone: rest dir}."""
    d = json.load(open(path))
    n = 0
    for name, c in d.get("clips", {}).items():
        if name not in speeds:
            continue
        mid, rng, rmax = _swing_targets(speeds[name])
        for bone in SWING_BONES:
            b = c.get("bones", {}).get(bone)
            if not b or "r" not in b:
                continue
            q2, _, _ = restyle_swing(np.array(b["r"], float).reshape(-1, 4), bone_dirs[bone], mid, rng, rmax)
            b["r"] = [round(float(x), 4) for x in q2.reshape(-1)]
            n += 1
    with open(path, "w") as f:
        json.dump(d, f, separators=(",", ":"))
    if log:
        log("jointlimits: %s - %d arm tracks re-centred" % (os.path.basename(path), n))
    return n


KNEE_BONES = ("LShin", "RShin")
KNEE_SOFT_FROM, KNEE_CAP = 100.0, 115.0


def compress_bend(q, soft_from=KNEE_SOFT_FROM, cap=KNEE_CAP):
    """Soft-cap a hinge's bend (the key's rotation angle from rest, deg): untouched up to soft_from, then eased
    so it never passes cap (tanh knee, no flat plateau).  -> (keys, old max deg, new max deg)"""
    q = np.asarray(q, float)
    w = np.clip(np.abs(q[:, 3]), 0, 1)
    ang = np.degrees(2 * np.arccos(w))
    span = cap - soft_from
    new = np.where(ang > soft_from, soft_from + span * np.tanh((ang - soft_from) / span), ang)
    s = np.ones_like(ang)
    m = ang > 1e-6
    s[m] = new[m] / ang[m]
    half_new = np.radians(new) / 2
    sinh_old = np.sqrt(np.maximum(1 - w * w, 0))
    axis = np.zeros((len(q), 3))
    axis[m] = q[m, :3] * np.sign(q[m, 3:4] + 1e-12) / sinh_old[m, None]
    q2 = np.concatenate([axis * np.sin(half_new)[:, None], np.cos(half_new)[:, None]], 1)
    q2[~m] = q[~m]
    q2 *= np.where((q2 * q).sum(1) < 0, -1.0, 1.0)[:, None]
    return q2, float(ang.max()), float(new.max())


def _edit_rotation_tracks(path, clips, bones, fn):
    """Apply fn(name, bone, keys) -> keys to the rotation tracks of `bones` in `clips` of a GLB, in place."""
    data = bytearray(open(path, "rb").read())
    j, bo = _chunks(bytes(data))
    names = {i: n.get("name") for i, n in enumerate(j["nodes"])}
    done, n = set(), 0
    for a in j.get("animations", []):
        nm = a.get("name", "")
        if nm not in clips:
            continue
        for ch in a["channels"]:
            nd = ch["target"].get("node")
            if ch["target"]["path"] != "rotation" or names.get(nd) not in bones:
                continue
            acc_i = a["samplers"][ch["sampler"]]["output"]
            if acc_i in done:
                continue
            acc = j["accessors"][acc_i]
            short = acc["componentType"] == 5122 and acc.get("normalized")
            bv = j["bufferViews"][acc["bufferView"]]
            off = bo + bv.get("byteOffset", 0) + acc.get("byteOffset", 0)
            size = 8 if short else 16
            raw = bytes(data[off:off + size * acc["count"]])
            q = (np.maximum(np.frombuffer(raw, np.int16).reshape(-1, 4) / 32767.0, -1.0) if short
                 else np.frombuffer(raw, np.float32).reshape(-1, 4)).astype(np.float64)
            q2 = fn(nm, names[nd], q)
            enc = (np.clip(np.round(q2 * 32767.0), -32767, 32767).astype(np.int16).tobytes() if short
                   else np.asarray(q2, np.float32).tobytes())
            data[off:off + size * acc["count"]] = enc
            done.add(acc_i)
            n += 1
    open(path, "wb").write(bytes(data))
    return n


def cap_running_knees(path, clips, soft_from=KNEE_SOFT_FROM, cap=KNEE_CAP, log=print):
    """compress_bend on both knees of every clip in `clips`, in place.  A footballer's heel recovery stays lower
    than a track sprinter's (knee ~110-120 deg, not 125-130): the ball stays close and the foot gets back down
    sooner.  -> {clip: (old max, new max)} for the left knee"""
    report = {}

    def fn(nm, bone, q):
        q2, old, new = compress_bend(q, soft_from, cap)
        if bone == "LShin":
            report[nm] = (old, new)
        return q2
    _edit_rotation_tracks(path, set(clips), KNEE_BONES, fn)
    if log:
        log("jointlimits: %d running loops' knee bend capped at %.0f deg" % (len(report), cap))
    return report


def cap_running_knees_rig_json(path, clips, soft_from=KNEE_SOFT_FROM, cap=KNEE_CAP, log=print):
    """The same on a flat rig JSON."""
    d = json.load(open(path))
    n = 0
    for name, c in d.get("clips", {}).items():
        if name not in clips:
            continue
        for bone in KNEE_BONES:
            b = c.get("bones", {}).get(bone)
            if not b or "r" not in b:
                continue
            q2, _, _ = compress_bend(np.array(b["r"], float).reshape(-1, 4), soft_from, cap)
            b["r"] = [round(float(x), 4) for x in q2.reshape(-1)]
            n += 1
    with open(path, "w") as f:
        json.dump(d, f, separators=(",", ":"))
    if log:
        log("jointlimits: %s - %d knee tracks capped" % (os.path.basename(path), n))
    return n


def clamp_rig_json(path, limits=ANKLE_LIMITS, rest=None, log=print, only=None):
    """The same limits on a flat rig JSON (Arena's soccer_rig.json: clips[name].bones[bone].r = flat xyzw keys)."""
    d = json.load(open(path))
    rest = rest or {}
    n = 0
    for name, c in d.get("clips", {}).items():
        if only is not None and not only(name):
            continue
        for bone, lim in limits.items():
            b = c.get("bones", {}).get(bone)
            if not b or "r" not in b:
                continue
            q = np.array(b["r"], float).reshape(-1, 4)
            q2, corr = clamp_quats(q, np.array(rest.get(bone, [0, 0, 0, 1]), float), lim)
            if corr > 1e-3:
                b["r"] = [round(float(x), 4) for x in q2.reshape(-1)]      # the rig JSON keeps 4 decimals
                n += 1
    with open(path, "w") as f:
        json.dump(d, f, separators=(",", ":"))
    if log:
        log("jointlimits: %s - %d bone tracks clamped" % (path, n))
    return n
