"""Live-capture solve: calibration, bone lock, missing joints, feet, metrics.

Works on MediaPipe-slot landmarks in rig axes (Y up, metres). The live loop
calls these every frame; the recorded clip then goes through jointtrack /
mocap IK, motionlib.clean_keys and tools/check_motion.py.
"""
from __future__ import annotations

import math

import numpy as np

from . import mocap as MC

# Bones used for length lock (parent landmark, child landmark).
LOCK_BONES = [
    (MC.SH_L, MC.EL_L), (MC.EL_L, MC.WR_L),
    (MC.SH_R, MC.EL_R), (MC.EL_R, MC.WR_R),
    (MC.HIP_L, MC.KN_L), (MC.KN_L, MC.AN_L),
    (MC.HIP_R, MC.KN_R), (MC.KN_R, MC.AN_R),
    (MC.SH_L, MC.SH_R), (MC.HIP_L, MC.HIP_R),
    (MC.HIP_L, MC.SH_L), (MC.HIP_R, MC.SH_R),
]
PARENT = {
    MC.EL_L: MC.SH_L, MC.WR_L: MC.EL_L,
    MC.EL_R: MC.SH_R, MC.WR_R: MC.EL_R,
    MC.KN_L: MC.HIP_L, MC.AN_L: MC.KN_L,
    MC.KN_R: MC.HIP_R, MC.AN_R: MC.KN_R,
    MC.HEEL_L: MC.AN_L, MC.TOE_L: MC.AN_L,
    MC.HEEL_R: MC.AN_R, MC.TOE_R: MC.AN_R,
    17: MC.WR_L, 19: MC.WR_L, 21: MC.WR_L,
    18: MC.WR_R, 20: MC.WR_R, 22: MC.WR_R,
    MC.EAR_L: MC.NOSE, MC.EAR_R: MC.NOSE,
}
# MediaPipe left/right swap pairs (same as mocap.LEFT / RIGHT, plus a few extras).
SWAP_PAIRS = list(zip(MC.LEFT, MC.RIGHT))
CONF_HOLD = 0.35
FOOT_Y = (MC.AN_L, MC.AN_R, MC.HEEL_L, MC.HEEL_R, MC.TOE_L, MC.TOE_R)


def empty_pose():
    return np.full((33, 3), np.nan), np.zeros(33)


def bone_lengths(P):
    out = []
    for a, b in LOCK_BONES:
        if np.isnan(P[a, 0]) or np.isnan(P[b, 0]):
            out.append(np.nan)
        else:
            out.append(float(np.linalg.norm(P[b] - P[a])))
    return np.array(out, float)


def bone_length_variance(frames):
    """Mean per-bone variance of length over a clip (metres^2) and RMS cm."""
    L = []
    for P in frames:
        L.append(bone_lengths(P))
    A = np.array(L, float)
    var = np.nanmean(np.nanvar(A, axis=0))
    rms_cm = 100.0 * math.sqrt(max(0.0, float(np.nanmean((A - np.nanmean(A, axis=0)) ** 2))))
    return float(var), float(rms_cm)


def jitter(frames):
    """Mean joint acceleration magnitude (m/s^2 at 1 frame unit; caller scales by fps^2)."""
    if len(frames) < 3:
        return 0.0
    A = np.array(frames, float)
    acc = A[2:] - 2 * A[1:-1] + A[:-2]
    mag = np.linalg.norm(acc, axis=-1)
    return float(np.nanmean(mag))


def foot_slide_cm(frames, ground_y=0.0, contact_h=0.04):
    """Mean horizontal travel of a planted ankle, centimetres per contact frame."""
    slides = []
    for side, an in (("L", MC.AN_L), ("R", MC.AN_R)):
        prev = None
        planted = False
        for P in frames:
            if np.isnan(P[an, 0]):
                prev, planted = None, False
                continue
            on = P[an, 1] <= ground_y + contact_h
            if on and planted and prev is not None:
                slides.append(100.0 * float(np.linalg.norm((P[an] - prev)[[0, 2]])))
            planted = on
            prev = P[an].copy()
    return float(np.mean(slides)) if slides else 0.0


def is_tpose(P, conf=None):
    """Wrists near shoulder height and out to the sides."""
    if np.isnan(P[[MC.SH_L, MC.SH_R, MC.WR_L, MC.WR_R, MC.HIP_L], 0]).any():
        return False
    torso = abs(0.5 * (P[MC.HIP_L, 1] + P[MC.HIP_R, 1]) - 0.5 * (P[MC.SH_L, 1] + P[MC.SH_R, 1])) + 1e-6
    ok = 0
    for wr, sh in ((MC.WR_L, MC.SH_L), (MC.WR_R, MC.SH_R)):
        if abs(P[wr, 1] - P[sh, 1]) < 0.35 * torso and abs(P[wr, 0] - P[sh, 0]) > 0.7 * torso:
            ok += 1
    return ok == 2


def is_apose(P):
    if np.isnan(P[[MC.SH_L, MC.SH_R, MC.WR_L, MC.WR_R], 0]).any():
        return False
    # wrists below shoulders, arms away from the body
    down = P[MC.WR_L, 1] < P[MC.SH_L, 1] - 0.05 and P[MC.WR_R, 1] < P[MC.SH_R, 1] - 0.05
    out = abs(P[MC.WR_L, 0] - P[MC.SH_L, 0]) > 0.08 and abs(P[MC.WR_R, 0] - P[MC.SH_R, 0]) > 0.08
    return bool(down and out)


class Calibration:
    """T-pose / A-pose bone lengths, standing height, ground plane."""

    def __init__(self):
        self.lengths = None          # (len(LOCK_BONES),)
        self.height_m = None
        self.ground_y = 0.0
        self.n = 0
        self.pose = None             # "t" | "a" | "stand"

    @property
    def ready(self):
        return self.lengths is not None and self.n >= 4

    def observe(self, P):
        kind = "t" if is_tpose(P) else ("a" if is_apose(P) else "stand")
        L = bone_lengths(P)
        if np.isnan(L).sum() > 3:
            return False
        if self.lengths is None:
            self.lengths = L.copy()
            self.n = 1
        else:
            # running median-ish: blend toward the new sample, ignore NaNs
            w = 1.0 / (self.n + 1)
            m = np.where(np.isnan(L), self.lengths, L)
            self.lengths = (1 - w) * np.where(np.isnan(self.lengths), m, self.lengths) + w * m
            self.n += 1
        feet = [P[i, 1] for i in FOOT_Y if not np.isnan(P[i, 1])]
        head = P[MC.NOSE, 1] if not np.isnan(P[MC.NOSE, 1]) else None
        if feet:
            g = float(np.min(feet))
            self.ground_y = g if self.n <= 1 else 0.8 * self.ground_y + 0.2 * g
        if feet and head is not None:
            h = float(head - min(feet) + 0.12)
            self.height_m = h if self.height_m is None else 0.8 * self.height_m + 0.2 * h
        self.pose = kind
        return True

    def as_dict(self):
        return {
            "ready": self.ready, "frames": self.n, "pose": self.pose,
            "height_m": None if self.height_m is None else round(float(self.height_m), 3),
            "ground_y": round(float(self.ground_y), 4),
            "bone_lengths_m": None if self.lengths is None else [round(float(x), 4) for x in self.lengths],
        }


def lock_bones(P, calib):
    """Keep parent joints, push children onto calibrated lengths along the observed direction."""
    if calib is None or not calib.ready:
        return P
    out = P.copy()
    for k, (a, b) in enumerate(LOCK_BONES):
        L = calib.lengths[k]
        if np.isnan(L) or L < 1e-4 or np.isnan(out[a, 0]) or np.isnan(out[b, 0]):
            continue
        d = out[b] - out[a]
        n = float(np.linalg.norm(d))
        if n < 1e-6:
            continue
        out[b] = out[a] + d * (L / n)
    return out


def apply_ground(P, calib):
    """Shift so the calibrated ground sits at y=0; scale to the calibrated height if we have one."""
    out = P.copy()
    if calib is not None and calib.ready:
        out[:, 1] -= calib.ground_y
        if calib.height_m and calib.height_m > 0.5:
            # keep the performer's measured height; do not rescale to the mannequin
            pass
    else:
        feet = [out[i, 1] for i in FOOT_Y if not np.isnan(out[i, 1])]
        if feet:
            out[:, 1] -= float(np.min(feet))
    return out


def hold_missing(P, conf, prev, img=None, size=None):
    """Low-confidence or out-of-frame joints: hold the last good point, never snap to 0.

    A held child is rebuilt from its parent plus the last bone offset so the limb
    stays attached. `img` is optional pixel landmarks (x, y, vis) for the out-of-frame test.
    """
    out = P.copy()
    c = np.asarray(conf, float) if conf is not None else np.ones(33)
    W = H = None
    if size is not None:
        W, H = float(size[0]), float(size[1])
    held = []
    for i in range(33):
        vis = float(c[i]) if i < len(c) else 0.0
        oof = False
        if img is not None and W and H and i < len(img):
            x, y = float(img[i][0]), float(img[i][1])
            oof = x < 0.01 * W or x > 0.99 * W or y < 0.01 * H or y > 0.99 * H
        missing = np.isnan(out[i, 0]) or vis < CONF_HOLD or oof
        if not missing:
            continue
        held.append(i)
        if prev is None or np.isnan(prev[i, 0]):
            continue
        parent = PARENT.get(i)
        if parent is not None and not np.isnan(out[parent, 0]) and not np.isnan(prev[parent, 0]):
            out[i] = out[parent] + (prev[i] - prev[parent])
        else:
            out[i] = prev[i]
    return out, held


def mirror_pose(P, conf=None, img=None):
    """Flip X and swap left/right labels (performer sees a mirror)."""
    out = P.copy()
    out[:, 0] *= -1.0
    c = None if conf is None else np.asarray(conf, float).copy()
    im = None if img is None else np.array(img, float).copy()
    if im is not None:
        # image x is mirrored in pixel space by the caller; here we only swap labels
        pass
    for a, b in SWAP_PAIRS:
        out[[a, b]] = out[[b, a]]
        if c is not None:
            c[a], c[b] = c[b], c[a]
        if im is not None:
            im[[a, b]] = im[[b, a]]
    return out, c, im


def _two_bone(hip, knee, ankle, target):
    """Analytic two-bone IK; returns new knee, ankle."""
    l1 = float(np.linalg.norm(knee - hip))
    l2 = float(np.linalg.norm(ankle - knee))
    d_vec = target - hip
    d = float(np.linalg.norm(d_vec))
    d = min(max(d, abs(l1 - l2) + 1e-4), l1 + l2 - 1e-4)
    direc = d_vec / (np.linalg.norm(d_vec) + 1e-9)
    target = hip + direc * d
    pole = (knee - hip) - np.dot(knee - hip, direc) * direc
    if np.linalg.norm(pole) < 1e-5:
        pole = np.array([0.0, 0.0, 1.0])
        pole = pole - np.dot(pole, direc) * direc
    pole /= np.linalg.norm(pole) + 1e-9
    a = (l1 * l1 - l2 * l2 + d * d) / (2.0 * d)
    h = math.sqrt(max(0.0, l1 * l1 - a * a))
    new_knee = hip + direc * a + pole * h
    return new_knee, target


class FootLocker:
    """Detect planted feet and pin them so they do not slide."""

    def __init__(self, contact_h=0.045, speed=0.35):
        self.contact_h = contact_h
        self.speed = speed
        self.lock = {"L": None, "R": None}     # world ankle position while planted
        self.prev = {"L": None, "R": None}

    def reset(self):
        self.lock = {"L": None, "R": None}
        self.prev = {"L": None, "R": None}

    def apply(self, P, dt, ground_y=0.0):
        out = P.copy()
        info = {}
        for side, hip, kn, an in (("L", MC.HIP_L, MC.KN_L, MC.AN_L), ("R", MC.HIP_R, MC.KN_R, MC.AN_R)):
            if np.isnan(out[[hip, kn, an], 0]).any():
                self.lock[side] = None
                info[side] = False
                continue
            spd = 0.0
            if self.prev[side] is not None:
                spd = float(np.linalg.norm((out[an] - self.prev[side])[[0, 2]])) / max(dt, 1e-4)
            on = out[an, 1] <= ground_y + self.contact_h and spd < self.speed
            if on:
                if self.lock[side] is None:
                    self.lock[side] = out[an].copy()
                    self.lock[side][1] = ground_y
                target = self.lock[side]
                knee, ankle = _two_bone(out[hip], out[kn], out[an], target)
                out[kn], out[an] = knee, ankle
                # keep heel/toe relative to the ankle
                for extra in ((MC.HEEL_L, MC.TOE_L) if side == "L" else (MC.HEEL_R, MC.TOE_R)):
                    if not np.isnan(P[extra, 0]):
                        out[extra] = P[extra] + (ankle - P[an])
                        out[extra, 1] = max(out[extra, 1], ground_y)
            else:
                self.lock[side] = None
            self.prev[side] = P[an].copy()
            info[side] = bool(on)
        return out, info


def fill_slots(P):
    """Copy a nearby joint into unused MediaPipe slots so the IK fitter sees 33 points."""
    from .jointtrack import FALLBACK
    out = P.copy()
    for slot, src in FALLBACK.items():
        if np.isnan(out[slot, 0]) and not np.isnan(out[src, 0]):
            out[slot] = out[src]
    return out


def mp_world_to_rig(world):
    """MediaPipe world (x right, y down, z away) -> rig (Y up)."""
    w = np.asarray(world, float)
    return np.stack([w[..., 0], -w[..., 1], -w[..., 2]], axis=-1)


def _bend(a, b, c):
    u = a - b
    v = c - b
    nu, nv = np.linalg.norm(u), np.linalg.norm(v)
    if nu < 1e-6 or nv < 1e-6:
        return 0.0
    ang = math.degrees(math.acos(float(np.clip(np.dot(u, v) / (nu * nv), -1, 1))))
    return float(np.clip(180.0 - ang, 0.0, 155.0))


def analytic_pose(P):
    """Fast landmark -> shared-skeleton pose for the live preview (no least squares).

    The recorded clip is still fitted with the offline mocap IK.
    """
    P = fill_slots(np.asarray(P, float))
    pose = {"flat": 1.0, "ground": True}
    h = float(MC.heading(P))
    pose["hips"] = (0.0, math.degrees(h), 0.0)
    R = MC._rotY(-h)
    B = P @ R.T

    def fwd_out(i, j, side):
        d = B[j] - B[i]
        n = float(np.linalg.norm(d))
        if n < 1e-6:
            return 0.0, 0.0
        d = d / n
        fwd = math.degrees(math.atan2(d[2], -d[1] + 1e-9))
        out = math.degrees(math.atan2(side * d[0], -d[1] + 1e-9))
        return float(np.clip(fwd, -80, 200)), float(np.clip(out, -30, 170))

    for side, sg, sh, el, wr, hp, kn, an in (
        ("L", 1.0, MC.SH_L, MC.EL_L, MC.WR_L, MC.HIP_L, MC.KN_L, MC.AN_L),
        ("R", -1.0, MC.SH_R, MC.EL_R, MC.WR_R, MC.HIP_R, MC.KN_R, MC.AN_R),
    ):
        f, o = fwd_out(sh, el, sg)
        pose["arm_" + side] = (f, o, 0.0)
        pose["elbow_" + side] = _bend(B[sh], B[el], B[wr])
        f, o = fwd_out(hp, kn, sg)
        pose["leg_" + side] = (f, o, 0.0)
        pose["knee_" + side] = _bend(B[hp], B[kn], B[an])
    # chest yaw from the shoulder line vs the hip line
    sh = B[MC.SH_L] - B[MC.SH_R]
    hp = B[MC.HIP_L] - B[MC.HIP_R]
    yaw = math.degrees(math.atan2(sh[2], sh[0]) - math.atan2(hp[2], hp[0]))
    pose["chest"] = (0.0, float(np.clip(yaw, -40, 40)), 0.0)
    pose["spine"] = tuple(0.4 * v for v in pose["chest"])
    return pose


def triangulate_dlt(p0, p1, P0, P1):
    """Two-view DLT. p0/p1 are (N,2) pixels, P0/P1 are 3x4 projection matrices. -> (N,3)."""
    p0 = np.asarray(p0, float)
    p1 = np.asarray(p1, float)
    X = np.zeros((len(p0), 3))
    for i in range(len(p0)):
        A = np.zeros((4, 4))
        A[0] = p0[i, 0] * P0[2] - P0[0]
        A[1] = p0[i, 1] * P0[2] - P0[1]
        A[2] = p1[i, 0] * P1[2] - P1[0]
        A[3] = p1[i, 1] * P1[2] - P1[1]
        _, _, vt = np.linalg.svd(A)
        h = vt[-1]
        X[i] = h[:3] / (h[3] if abs(h[3]) > 1e-9 else 1e-9)
    return X
