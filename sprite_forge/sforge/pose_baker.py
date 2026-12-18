"""#829 solved-pose baker: two-bone reach + named-bone grip targets baked to a clip.

One transition (carry -> high catch) is generated inside Sprite Forge: key
poses are corrected by a two-bone reach (arm euler + elbow hinge solved
numerically against the shared-skeleton FK in sforge.rig) so the named grip
bones land on their targets, then baked to a motion record (and optionally
a GLB clip). A comparison report measures the baked result against the
plain crossfade "original" (per-channel deltas + hand-path error).

The 95-mesh / 52-joint contract is untouched: the baker writes motion
records through the same MotionLibrary format as every other clip.
"""
from __future__ import annotations

import numpy as np

from . import rig
from .motions import Motion, _lerp_pose


# ---------------------------------------------------------------- hands

# the "hands" grip holds a ball: the palms land on its SIDES, clearing the
# surface by the shared fit clearance (sport_profiles BALL gaelic radius
# 0.11 m + clearance 0.012 m). This is the "hand clearance within the
# target" of the #829 AC4 offline check.
PALM_SPLIT_M = 0.122


def grip_targets(grip, split=PALM_SPLIT_M):
    """(bone, xyz) -> [(hand_bone, target)]; 'hands' splits around the ball."""
    if grip is None:
        return []
    bone, xyz = grip
    xyz = np.asarray(xyz, dtype=np.float64)
    if bone == "hands":
        return [("hand_L", tuple(xyz + (split, 0.0, 0.0))),
                ("hand_R", tuple(xyz - (split, 0.0, 0.0)))]
    return [(bone, tuple(xyz))]


def hand_point(pose, side):
    """world xyz of the named grip bone (hand_L / hand_R), palm offset."""
    st = rig.evaluate(pose)
    return rig._pt(st.world, "hand_" + side, (0.0, -0.08, 0.04))


def hand_error(pose, side, target):
    return float(np.linalg.norm(hand_point(pose, side) - np.asarray(target, dtype=np.float64)))


# ---------------------------------------------------------------- two-bone reach

def two_bone_reach(pose, side, target, iters=120, start_step=10.0):
    """Adjust arm_<side> euler + elbow_<side> so hand_<side> lands on target.

    Coordinate descent on the four arm channels against the FK; returns a
    NEW pose dict. Purely numeric - no solver state, deterministic.
    """
    akey, ekey = "arm_" + side, "elbow_" + side
    p = dict(pose)
    step = float(start_step)
    best = hand_error(p, side, target)
    for _ in range(iters):
        improved = False
        base = np.array(list(p.get(akey, (0.0, 0.0, 0.0))) + [float(p.get(ekey, 0.0))], dtype=np.float64)
        for i in range(4):
            for d in (+1.0, -1.0):
                trial = base.copy()
                trial[i] += d * step
                p2 = dict(p)
                p2[akey] = tuple(float(x) for x in trial[:3])
                p2[ekey] = float(trial[3])
                e2 = hand_error(p2, side, target)
                if e2 < best - 1e-9:
                    best, p, improved = e2, p2, True
                    base = trial
        if not improved:
            step *= 0.5
            if step < 0.05:
                break
    return p


# ---------------------------------------------------------------- bake

def bake_transition(name, keys, desc="", category="Baked", subsample=8):
    """keys = [(t, pose, grip)] where grip is (bone_name, xyz) or None.

    Applies the two-bone reach for each named grip bone at each key and
    returns (Motion, per-key reach errors). Between authored keys the grip
    target interpolates and the reach re-solves at `subsample` sub-keys, so
    the hands track the ball hold along the transition (#829 AC4: no ball
    clipping and hand clearance within the target offline), not only at the
    authored poses.
    """
    out_keys, errors = [], []

    def _grip_at(g0, g1, a):
        if g0 is None or g1 is None:
            return None
        b0, x0 = g0
        b1, x1 = g1
        if b0 != b1:
            return None
        x = (1.0 - a) * np.asarray(x0, dtype=np.float64) + a * np.asarray(x1, dtype=np.float64)
        return (b0, tuple(x))

    for k in range(len(keys) - 1):
        t0, pose0, grip0 = keys[k]
        t1, _pose1, grip1 = keys[k + 1]
        for j in range(subsample):
            a = j / float(subsample)
            t = t0 + (t1 - t0) * a
            p = _lerp_pose(pose0, keys[k + 1][1], a)
            for bone, xyz in grip_targets(_grip_at(grip0, grip1, a)):
                s = bone.replace("hand_", "")
                p = two_bone_reach(p, s, xyz)
                errors.append({"t": round(t, 3), "hand": s, "error_m": round(hand_error(p, s, xyz), 4)})
            out_keys.append((t, p))
    t, pose, grip = keys[-1]
    p = dict(pose)
    for bone, xyz in grip_targets(grip):
        s = bone.replace("hand_", "")
        p = two_bone_reach(p, s, xyz)
        errors.append({"t": t, "hand": s, "error_m": round(hand_error(p, s, xyz), 4)})
    out_keys.append((t, p))
    return Motion(name, keys=out_keys, loop=False, desc=desc, category=category), errors


def plain_transition(name, keys, desc="", category="Baked"):
    """the "original": the same keys with no reach pass (bare crossfade)"""
    return Motion(name, keys=[(t, p) for t, p, _g in keys], loop=False, desc=desc, category=category)


# ---------------------------------------------------------------- compare

def _channels(pose):
    out = {}
    for k, v in pose.items():
        if isinstance(v, (tuple, list)):
            out[k] = np.asarray(v, dtype=np.float64)
        elif isinstance(v, (int, float)):
            out[k] = np.array([float(v)])
    return out


def compare(a, b, n=33):
    """per-channel |delta| between two motions sampled at n steps"""
    rows = {}
    for i in range(n):
        t = i / (n - 1)
        pa, _ = a.sample(t)
        pb, _ = b.sample(t)
        ca, cb = _channels(pa), _channels(pb)
        for k in set(ca) | set(cb):
            va, vb = ca.get(k, np.zeros(1)), cb.get(k, np.zeros(1))
            m = max(len(va), len(vb))
            va, vb = np.resize(va, m), np.resize(vb, m)
            d = float(np.max(np.abs(va - vb)))
            r = rows.setdefault(k, {"mean": 0.0, "max": 0.0})
            r["mean"] += d / n
            r["max"] = max(r["max"], d)
    for r in rows.values():
        r["mean"] = round(r["mean"], 3)
        r["max"] = round(r["max"], 3)
    return rows


def hand_path_error(motion, grip_by_t, n=33):
    """distance from hand to its grip target along the sampled path"""
    errs = []
    for i in range(n):
        t = i / (n - 1)
        pose, _ = motion.sample(t)
        for grip in grip_by_t:
            for bone, xyz in grip_targets(grip):
                s = bone.replace("hand_", "")
                errs.append(hand_error(pose, s, xyz))
    return {"mean_m": round(float(np.mean(errs)), 4), "max_m": round(float(np.max(errs)), 4)}


def ball_head_clearance(motion, radius_m, n=33):
    """#829 AC4 offline check: no ball clipping along the transition.

    The ball rides the pose's ball binding (hands, on the carry->high-catch
    reference). Report its surface clearance to the head joint over the
    sampled path: negative min_m means the ball clips the head. Offline
    proxy only - owner visual review still gates acceptance.
    """
    vals = []
    for i in range(n):
        t = i / (n - 1)
        pose, _ = motion.sample(t)
        st = rig.evaluate(pose)
        if st.ball_pos is None:
            continue
        head = rig._pt(st.world, "head", (0.0, 0.06, 0.0))
        vals.append(float(np.linalg.norm(np.asarray(st.ball_pos, dtype=np.float64)
                                         - np.asarray(head, dtype=np.float64))
                          - float(radius_m)))
    return {"min_m": round(min(vals), 4), "mean_m": round(float(np.mean(vals)), 4),
            "samples": len(vals)}


def palm_ball_clearance(motion, radius_m, clearance_m, n=33):
    """#829 AC4 offline check: hand clearance within the target.

    The ball rides the palm midpoint (ball='hands'); each palm must stay
    outside the ball surface by the shared fit clearance target. Reports the
    surface gap per palm along the path (facts only - the owner's visual
    review gates acceptance).
    """
    gaps = []
    for i in range(n):
        t = i / (n - 1)
        pose, _ = motion.sample(t)
        st = rig.evaluate(pose)
        if st.ball_pos is None:
            continue
        for s in ("L", "R"):
            palm = hand_point(pose, s)
            gaps.append(float(np.linalg.norm(palm - np.asarray(st.ball_pos, dtype=np.float64))
                              - float(radius_m)))
    return {"target_m": round(float(clearance_m), 4),
            "min_m": round(min(gaps), 4), "max_m": round(max(gaps), 4)}


# ---------------------------------------------------------------- the reference transition

def carry_to_high_catch():
    """the #829 reference: carry (ball at chest) -> anticipation -> high catch"""
    carry = dict(hips=(8, 0, 0), spine=(4, 0, 0), chest=(2, 0, 0), neck=(-6, 0, 0),
                 leg_L=(12, 4, 0), leg_R=(8, 4, 0), knee_L=18, knee_R=14,
                 arm_L=(30, -8, 0), arm_R=(28, -6, 0), elbow_L=78, elbow_R=76, ball="hands")
    load = dict(hips=(14, 0, 0), spine=(8, 0, 0), chest=(4, 0, 0), neck=(-14, 0, 0),
                leg_L=(30, 6, 0), leg_R=(22, 6, 0), knee_L=42, knee_R=36,
                arm_L=(52, -12, 0), arm_R=(50, -10, 0), elbow_L=92, elbow_R=90, ball="hands")
    rise = dict(hips=(4, 0, 0), spine=(2, 0, 0), chest=(-2, 0, 0), neck=(2, 0, 0),
                leg_L=(16, 5, 0), leg_R=(12, 5, 0), knee_L=22, knee_R=18,
                arm_L=(104, -15, 0), arm_R=(102, -13, 0), elbow_L=58, elbow_R=56, ball="hands")
    high_catch = dict(hips=(-6, 0, 0), spine=(-4, 0, 0), chest=(-6, 0, 0), neck=(12, 0, 0),
                      leg_L=(6, 4, 0), leg_R=(2, 4, 0), knee_L=10, knee_R=8,
                      arm_L=(150, -18, 0), arm_R=(148, -16, 0), elbow_L=22, elbow_R=20, ball="hands")
    keys = [
        (0.00, carry, ("hands", (0.00, 1.25, 0.28))),
        (0.25, load, ("hands", (0.00, 1.38, 0.32))),
        (0.50, rise, ("hands", (0.00, 1.72, 0.28))),
        (1.00, high_catch, ("hands", (0.00, 1.92, 0.18))),
    ]
    return keys
