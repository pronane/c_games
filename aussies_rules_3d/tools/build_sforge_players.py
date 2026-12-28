#!/usr/bin/env python3
"""Build public/assets/afl_player.glb from the ten footballers stored in Sprite Forge.

The heroes (sprite_forge/library_owned/src/meshy/hero: gaelic/v0..v4 and aussie/v5..v9, generated, fictional) are fitted to
the 52-joint skeleton the game already uses, so every clip, contact time and motion sidecar stays valid; only what is
drawn changes.  The generic work is in sprite_forge/sforge/herofit.py.  Skeleton and clips are copied from --base.

    python3 tools/build_sforge_players.py            # writes public/assets/afl_player.glb

Needs the Sprite Forge Python packages (numpy, scipy, opencv, pyfqmr, xatlas, pillow).
Per look: v<n>_body (skin and hair), _jersey, _shorts, _socks, _boots, each with _lod1 and _lod2.  The regions of one
level are cut from one closed surface with their borders locked, so kit and skin meet exactly at every level.
"""
from __future__ import annotations

import argparse
import hashlib
import io
import json
import struct
import sys
from pathlib import Path

import cv2
import numpy as np
from PIL import Image
from scipy.spatial import cKDTree

GAME = Path(__file__).resolve().parents[1]
SF = GAME.parent / "sprite_forge"
sys.path.insert(0, str(SF))

from sforge import gamemesh as GM  # noqa: E402
from sforge import gltfread as GR  # noqa: E402
from sforge import herofit as HF  # noqa: E402
from sforge.bindconform import minrot  # noqa: E402

HEROES = SF / "library_owned" / "src" / "meshy" / "hero"
# the first five are shared with Gaelic football; the others were made for this game, sleeveless from the start
LOOKS = [("gaelic", v) for v in range(5)] + [("aussie", v) for v in range(5, 10)]
OUT = GAME / "public" / "assets" / "afl_player.glb"
N_HEROES = len(LOOKS)
FINGERS = ("thumb", "index", "middle", "ring", "pinky")

# level -> skin, jersey, shorts, socks, boots triangles, skin texture size
LEVELS = [((14000, 6000, 3000, 2200, 2400), 1024), ((6500, 2600, 1300, 900, 1100), 512), ((2600, 1000, 520, 360, 420), 256)]
REGIONS = (HF.SKIN, HF.JERSEY, HF.SHORTS, HF.SOCKS, HF.BOOTS)
PART = {HF.SKIN: "body", HF.JERSEY: "jersey", HF.SHORTS: "shorts", HF.SOCKS: "socks", HF.BOOTS: "boots"}

# mixamo joint -> game joint
TO_GAME = {"Hips": "pelvis", "Spine": "spine_01", "Spine1": "spine_02", "Spine2": "spine_03", "Neck": "neck_01",
           "Head": "head", "HeadTop_End": "head", "headfront": "head"}
for _s, _S in (("l", "Left"), ("r", "Right")):
    TO_GAME.update({_S + "Shoulder": "clavicle_" + _s, _S + "Arm": "upperarm_" + _s, _S + "ForeArm": "lowerarm_" + _s,
                    _S + "Hand": "hand_" + _s, _S + "HandMiddle4": "hand_" + _s, _S + "UpLeg": "thigh_" + _s,
                    _S + "Leg": "calf_" + _s, _S + "Foot": "foot_" + _s, _S + "ToeBase": "ball_" + _s, _S + "Toe_End": "ball_" + _s})


def read_rig(gl, bufs):
    skin = gl["skins"][0]
    names = [gl["nodes"][k]["name"] for k in skin["joints"]]
    ibm = np.asarray(GR.accessor(gl, bufs, skin["inverseBindMatrices"]), float).reshape(-1, 4, 4).transpose(0, 2, 1)
    return names, {n: np.linalg.inv(m)[:3, 3] for n, m in zip(names, ibm)}


def herofit_bind(heads):
    """The game's bind positions under the names herofit.Conform uses."""
    b = {"neck": heads["neck_01"], "head": heads["head"]}
    for s in "lr":
        for k, j in (("arm", "upperarm"), ("fore", "lowerarm"), ("hand", "hand"), ("thigh", "thigh"), ("shin", "calf"), ("foot", "foot")):
            b[f"{s.upper()}_{k}"] = heads[f"{j}_{s}"]
    return b


SOCK_TOP = (0.455, 0.30, 0.44, 0.47, 0.32, 0.46, 0.33, 0.45, 0.31, 0.44)               # some pull their socks up, some do not
SHORTS_HEM = {5: 0.825, 7: 0.79}                         # these two wear white tights under their shorts: bare legs instead


def cut_guernsey(h, v):
    """Cut the kit out along the same shaped lines on every hero: sleeveless armholes, a scooped neck, a hem over the
    shorts.  The heroes' own colours are no guide: they carry different trim, armbands, knee bands and even sleeves."""
    n = len(h.V)
    x, y, z = h.V.T
    w = {k: h.W[:, h.bones.index(k)] for k in h.bones}
    neck, hip = h.heads["Neck"], h.heads["Hips"]
    arm = HF._smooth(h.F, n, sum(w[k] for k in w if any(t in k for t in ("Arm", "Hand"))), 12)
    turn = np.arctan2(x - neck[0], z - neck[2])               # 0 at the front, +-pi at the back
    rim = neck[1] + 0.052 - 0.066 * np.clip(np.cos(turn), 0, 1) ** 1.5
    if LOOKS[v][0] == "aussie":                               # their collars stand higher at the back
        rim = rim + 0.034 * np.clip(-np.cos(turn), 0, 1) ** 0.5
    top = np.minimum((0.40 - arm) * 0.35, HF._smooth(h.F, n, rim - y, 4))
    # the shorts end where their cloth does: the lowest point of the wide part of the thigh
    r, g, b = h.RGB.T
    cloth = ((np.abs(g - b) < 0.06) & (np.abs(r - g) < 0.10) & (h.RGB.max(1) > 0.5)) | ((r > 0.55) & (np.abs(g - b) < 0.08) & (r - g > 0.12))
    leg = (y > 0.62) & (y < 0.82) & (arm < 0.2)
    hem = np.percentile(y[leg & cloth], 0.5) if (leg & cloth).sum() > 50 else 0.725
    hem = max(hem, SHORTS_HEM.get(v, 0))
    kit = np.minimum(top, y - hem)
    st = {"V": h.V, "N": h.N, "RGB": h.RGB, "W": h.W, "F": h.F, "TUV": h.tri_uv, "L": np.zeros(len(h.F), int),
          "waist": y - (hip[1] - 0.035), "sock": SOCK_TOP[v] - y, "boot": 0.118 - y, "fields": ("waist", "sock", "boot")}

    def split(field, where, yes):
        nonlocal st
        f = st[field] if isinstance(field, str) else field
        st, f = HF._cut(st, f, st["L"] == where)
        st["L"] = np.where((st["L"] == where) & HF._side(st["F"], f), yes, st["L"])

    split(kit, HF.SKIN, HF.SHORTS)
    split("waist", HF.SHORTS, HF.JERSEY)
    split("sock", HF.SKIN, HF.SOCKS)
    split("boot", HF.SOCKS, HF.BOOTS)
    st["L"] = HF._tidy(st["F"], st["L"], len(st["V"]), 150)
    return st


def paint_skin(h, st, white_kit=False, back=0.0):
    """Armbands, wristbands, knee bands and sleeves left on what is now bare skin take the player's own skin colour."""
    size = h.image.shape[0]
    c = st["V"][st["F"]].mean(1)
    body = (st["L"] == HF.SKIN) & ((c[:, 1] < h.heads["Neck"][1] + 0.075) | (
        (c[:, 1] < h.heads["Neck"][1] + back) & (c[:, 2] < h.heads["Neck"][2] + 0.04)))
    nape = np.zeros((size, size), np.uint8)                   # above that only red collar, never hair
    for t in np.round((st["TUV"][(st["L"] == HF.SKIN) & (c[:, 1] < h.heads["Neck"][1] + 0.14)] % 1.0) * size * 16).astype(np.int32):
        cv2.fillConvexPoly(nape, t, 255, shift=4)
    mask = np.zeros((size, size), np.uint8)
    px = np.round((st["TUV"][body] % 1.0) * size * 16).astype(np.int32)
    for t in px:
        cv2.fillConvexPoly(mask, t, 255, shift=4)
    mask = cv2.dilate(mask, np.ones((9, 9), np.uint8)) > 0
    # the forearm is bare on every hero: take the reference there, away from wristbands
    w = h.W[:, h.bones.index("LeftForeArm")] + h.W[:, h.bones.index("RightForeArm")] > 0.95
    ref = np.median(h.RGB[w], 0)
    for _ in range(3):
        ref = np.median(h.RGB[w][np.abs(h.RGB[w] - ref).max(1) < 0.12], 0)
    img = cv2.GaussianBlur(h.image, (0, 0), 1).astype(np.float32) / 255
    lum = img @ np.float32([0.3, 0.59, 0.11])
    tone = ref * (lum / max(float(ref @ [0.3, 0.59, 0.11]), 1e-3))[..., None]
    off = np.abs(img - tone).max(2) / np.maximum(img.max(2), 0.15)
    level = lum / float(ref @ [0.3, 0.59, 0.11])
    bad = mask & ((off > 0.17) | (level > 1.55) | (level < 0.35))
    red = (nape > 0) & (img[..., 0] - img[..., 1] > 0.35) & (np.abs(img[..., 1] - img[..., 2]) < 0.10)
    if white_kit:                                             # the last of a white collar on the neck
        red |= (nape > 0) & (img.min(2) > 0.62) & (np.ptp(img, axis=2) < 0.14)
    bad, mask = bad | red, mask | (cv2.dilate(red.astype(np.uint8), np.ones((31, 31), np.uint8)) > 0)
    bad = cv2.morphologyEx(bad.astype(np.uint8), cv2.MORPH_CLOSE, np.ones((15, 15), np.uint8))
    a = cv2.GaussianBlur(cv2.dilate(bad, np.ones((13, 13), np.uint8)).astype(np.float32), (0, 0), 5)[..., None] * mask[..., None]
    rng = np.random.default_rng(1053)
    grain = cv2.GaussianBlur(rng.normal(0, 1, (size, size)).astype(np.float32), (0, 0), 3)[..., None] * 0.05
    # the colour of the good skin nearby, so a patch does not show as a band of another shade
    good = (mask & (a[..., 0] < 0.02)).astype(np.float32)[..., None]
    small = lambda q: cv2.resize(q, (size // 8, size // 8), interpolation=cv2.INTER_AREA)  # noqa: E731
    num, den = cv2.GaussianBlur(small(img * good), (0, 0), 14), cv2.GaussianBlur(small(good), (0, 0), 14)[..., None]
    local = cv2.resize((num + ref.astype(np.float32) * 0.02) / (den + 0.02), (size, size), interpolation=cv2.INTER_LINEAR)
    out = h.image / 255.0 * (1 - a) + np.clip(local * (1 + grain), 0, 1) * a
    h.image = (out * 255).round().astype(np.uint8)


def black_boots(h, st):
    """Red soles and laces would clash with every other club."""
    size = h.image.shape[0]
    mask = np.zeros((size, size), np.uint8)
    for t in np.round((st["TUV"][st["L"] == HF.BOOTS] % 1.0) * size * 16).astype(np.int32):
        cv2.fillConvexPoly(mask, t, 255, shift=4)
    mask = cv2.dilate(mask, np.ones((9, 9), np.uint8)) > 0
    img = h.image.astype(np.float32) / 255
    mx, mn = img.max(2), img.min(2)
    red = mask & (mx - mn > 0.25 * np.maximum(mx, 0.2)) & (img[..., 0] == mx)
    sock = mask & (mn > 0.55)
    img[red] = np.repeat((0.12 + 0.6 * mx[red])[:, None], 3, 1)
    img[sock] = img[sock] * 0.16
    h.image = (img * 255).round().astype(np.uint8)


def shave_sleeves(h):
    """The heroes were generated in short sleeves whose colour was later painted over with skin, which left a ledge
    round each upper arm.  Pull whatever stands out back to the line from the shoulder to just below the ledge."""
    V = h.V.copy()
    touched = np.zeros(len(V), bool)
    for S in ("Left", "Right"):
        a, e = h.heads[S + "Arm"], h.heads[S + "ForeArm"]
        L = np.linalg.norm(e - a)
        d = (e - a) / L
        w = h.W[:, h.bones.index(S + "Arm")] + h.W[:, h.bones.index(S + "ForeArm")]
        u = (V - a) @ d / L
        m = np.nonzero((w > 0.6) & (u > 0.15) & (u < 1.25))[0]
        side = np.cross(d, [0, 0, 1.0])
        side /= np.linalg.norm(side)
        up = np.cross(side, d)
        q = V[m] - a - np.outer(u[m] * L, d)
        r, th = np.linalg.norm(q, axis=1), np.arctan2(q @ up, q @ side)
        bins, ring = 24, np.linspace(0.15, 1.25, 56)
        R = np.full((len(ring), bins), np.nan)
        ui, ti = np.searchsorted(ring, u[m]).clip(0, len(ring) - 1), ((th / (2 * np.pi) + 0.5) * bins).astype(int) % bins
        for i in range(len(ring)):
            for j in range(bins):
                k = (ui == i) & (ti == j)
                if k.any():
                    R[i, j] = np.median(r[k])
        for j in range(bins):
            ok = ~np.isnan(R[:, j])
            R[:, j] = np.interp(ring, ring[ok], R[ok, j]) if ok.any() else np.nanmedian(R)
        mean = R.mean(1)
        fall = mean[:-3] - mean[3:]                           # the ledge is the sharpest drop in girth
        lo = 12
        i = lo + int(fall[lo:44].argmax())
        i0, i1 = max(i - 20, 0), min(i + 6, len(ring) - 1)
        line = R.copy()
        for k in range(i0, i1 + 1):
            t = (k - i0) / (i1 - i0)
            line[k] = np.minimum(R[k], R[i0] * (1 - t) + R[i1] * t + 0.004 * np.sin(np.pi * t))
        line = np.apply_along_axis(lambda c: np.convolve(np.pad(c, 2, mode="edge"), [0.1, 0.2, 0.4, 0.2, 0.1], "valid"), 0, line)
        line = 0.5 * line + 0.25 * (np.roll(line, 1, 1) + np.roll(line, -1, 1))
        want = line[ui, ti]
        fade = np.clip((u[m] - ring[i0]) / 0.12, 0, 1) * np.clip((ring[i1] + 0.10 - u[m]) / 0.08, 0, 1)
        nr = r + (np.minimum(want, r) - r) * fade
        V[m] += q * (nr / np.maximum(r, 1e-6) - 1)[:, None]
        touched[m] = True
    soft = HF._smooth(h.F, len(V), V, 6)
    k = HF._smooth(h.F, len(V), touched.astype(float), 6)[:, None]
    h.V = V * (1 - k) + soft * k
    h.N = GM.vertex_normals(h.V, h.F)


def fit_fingers(P, N, lab, J, heads, s):
    """Carry each finger, segment by segment, onto the game's finger joints.  -> (V, N, finger weights by joint)"""
    V, M, W = P.copy(), N.copy(), {}
    ramp = lambda t: np.clip(t, 0, 1) ** 2 * (3 - 2 * np.clip(t, 0, 1))  # noqa: E731
    for d, f in enumerate(FINGERS):
        m = np.nonzero(lab == d)[0]
        if not len(m):
            continue
        T = [heads[f"{f}_0{k}_{s}"] for k in (1, 2, 3)]
        T.append(T[2] + (T[2] - T[1]) * 0.9)
        S = J[d]
        axis = (S[3] - S[0]) / np.linalg.norm(S[3] - S[0])
        t = (P[m] - S[0]) @ axis
        cuts = [(S[k] - S[0]) @ axis for k in range(3)]
        on = [np.ones(len(m))] + [ramp((t - c + 0.006) / 0.012) for c in cuts[1:]] + [np.zeros(len(m))]
        base = ramp((t + 0.012) / 0.024)                      # the knuckle blends into the palm
        X, Y = np.zeros((len(m), 3)), np.zeros((len(m), 3))
        for k in range(3):
            w = (on[k] - on[k + 1])[:, None]
            a, b = S[k + 1] - S[k], T[k + 1] - T[k]
            u = a / np.linalg.norm(a)
            R = minrot(a, b)
            A = R @ (np.eye(3) + (np.linalg.norm(b) / np.linalg.norm(a) - 1) * np.outer(u, u))
            X += w * ((P[m] - S[k]) @ A.T + T[k])
            Y += w * (N[m] @ R.T)
            full = np.zeros(len(P))
            full[m] = w[:, 0] * base
            W[f"{f}_0{k + 1}_{s}"] = full
        V[m] = P[m] * (1 - base[:, None]) + X * base[:, None]
        M[m] = N[m] * (1 - base[:, None]) + Y * base[:, None]
    M /= np.maximum(np.linalg.norm(M, axis=1, keepdims=True), 1e-9)
    return V, M, W


def jersey_uv(V, F, top, hem):
    """Guernsey atlas layout (src/render/guernsey.ts): front panel u 0-.5, back panel u .5-1, both v 0-.5 from the
    shoulder down.  Vertices on the side seams are doubled so each panel keeps its own edge."""
    c = V[F].mean(1)
    zc = np.interp(c[:, 1], *_centre_line(V))
    front = c[:, 2] >= zc
    half = np.percentile(np.abs(V[:, 0]), 99)
    out_v, out_f, uv = [], np.zeros_like(F), []
    base = 0
    for side, sel in ((1.0, front), (-1.0, ~front)):
        u, f = HF._sub(F[sel])
        P = V[u]
        z = (P[:, 2] - np.interp(P[:, 1], *_centre_line(V))) * side
        ang = np.clip(np.arctan2(P[:, 0] * side, np.maximum(z, 0)) / (np.pi / 2), -1, 1)
        # mostly straight across the body, so stripes hang straight as they do on cut cloth; a little of the wrap angle
        # keeps the sides from smearing
        t = 0.5 + 0.496 * (0.85 * np.clip(P[:, 0] * side / half, -1, 1) + 0.15 * ang)
        uv.append(np.stack([(0 if side > 0 else 0.5) + 0.5 * t, np.clip((top - P[:, 1]) / (top - hem), 0.004, 0.996) * 0.5], 1))
        out_v.append(u)
        out_f[sel] = f + base
        base += len(u)
    return np.concatenate(out_v), out_f, np.concatenate(uv)


def _centre_line(V):
    ys = np.linspace(V[:, 1].min(), V[:, 1].max(), 12)
    zs = [np.median(V[np.abs(V[:, 1] - y) < 0.05][:, 2]) if (np.abs(V[:, 1] - y) < 0.05).any() else 0 for y in ys]
    return ys, np.convolve(np.pad(zs, 1, mode="edge"), [0.25, 0.5, 0.25], "valid")


def build_hero(v, names, heads):
    sport = LOOKS[v][0]
    h = HF.load_hero(str(HEROES / sport / f"v{v}" / "rigged.glb"))
    if sport == "gaelic":
        shave_sleeves(h)
    st = cut_guernsey(h, v)
    paint_skin(h, st, sport == "aussie", 0.105 if v == 5 else 0.0)  # v5 has a dark collar
    black_boots(h, st)
    bind = herofit_bind(heads)
    pose = HF.Conform(h, st, bind)
    hi = {b: i for i, b in enumerate(h.bones)}
    ix = {n: i for i, n in enumerate(names)}
    # tell the fingers apart once, on the full surface: the lower levels have too few hand vertices to do it
    full = np.unique(st["F"][st["L"] == HF.SKIN])
    remap = np.full(len(st["V"]), -1)
    remap[full] = np.arange(len(full))
    fF = remap[st["F"][st["L"] == HF.SKIN]]
    fV, fW = pose(st["V"][full], st["N"][full], st["W"][full])[0], st["W"][full]
    near = cKDTree(st["V"][full])
    hands = {}
    for S, s, x in (("Left", "l", -1.0), ("Right", "r", 1.0)):
        inh = fW[:, hi[S + "Hand"]] + fW[:, hi[S + "HandMiddle4"]] > 0.5
        wrist = heads["hand_" + s]
        d = wrist - heads["lowerarm_" + s]
        d /= np.linalg.norm(d)
        normal = HF.palm_normal(fV, inh, wrist, d, np.array([x, 0, 0.2]))
        lab, J = HF.find_fingers(fV, fF, inh, wrist, d, normal, np.array([0, 0, 1.0]))
        # turn the open hand onto the game's hand before the fingers: knuckles to knuckles
        src = np.stack([J[k, 0] for k in range(1, 5)]) - wrist
        dst = np.stack([heads[f"{f}_01_{s}"] for f in FINGERS[1:]]) - wrist
        U, _, Vt = np.linalg.svd(src.T @ dst)
        R = (U @ np.diag([1, 1, np.sign(np.linalg.det(U @ Vt))]) @ Vt).T
        hands[s] = (S, wrist, lab, (J - wrist) @ R.T + wrist, R)
    levels = []
    for tris, res in LEVELS:
        parts = [HF.reduce_region(st, r, n, 0.55 if r == HF.SKIN else None) for r, n in zip(REGIONS, tris)]
        (parts[0], parts[4]), tex = HF.bake_skin(st, h.image, [parts[0], parts[4]], res, head_y=h.heads["Neck"][1] + 0.01)
        of = near.query(parts[0].V)[1]
        for p in parts:
            p.V, p.N = pose(p.V, p.N, p.W)
        skin = parts[0]
        fw = {}
        for s, (S, wrist, lab, J, R) in hands.items():
            w = (skin.W[:, hi[S + "Hand"]] + skin.W[:, hi[S + "HandMiddle4"]])[:, None]
            skin.V = skin.V * (1 - w) + ((skin.V - wrist) @ R.T + wrist) * w
            skin.N = skin.N * (1 - w) + (skin.N @ R.T) * w
            skin.V, skin.N, more = fit_fingers(skin.V, skin.N, lab[of], J, heads, s)
            fw.update({k: (q, "hand_" + s) for k, q in more.items()})
        for p in parts:
            G = np.zeros((len(p.V), len(names)))
            for b, i in hi.items():
                G[:, ix[TO_GAME[b]]] += p.W[:, i]
            if p is skin:
                for j, (q, hand) in fw.items():
                    G[:, ix[j]] = q * G[:, ix[hand]]
                for s in "lr":
                    G[:, ix["hand_" + s]] -= sum(G[:, ix[j]] for j in fw if j.endswith("_" + s))
            p.W = np.maximum(G, 0)
        lift = parts[4].V[:, 1].min()                         # soles on the turf
        parts[4].V[:, 1] -= lift * np.clip((0.10 - parts[4].V[:, 1]) / 0.10, 0, 1)
        levels.append((parts, tex))
    return levels


def pack_weights(W):
    top = np.argsort(-W, 1, kind="stable")[:, :4]
    w = np.take_along_axis(W, top, 1)
    w /= np.maximum(w.sum(1, keepdims=True), 1e-9)
    q = np.floor(w * 255).astype(int)
    q[:, 0] += 255 - q.sum(1)
    top[q == 0] = 0
    return top.astype(np.uint8), q.astype(np.uint8)


def small_normals(N):
    """KHR_mesh_quantization: a normal in four bytes, not twelve.  Under half a degree out."""
    return np.c_[(N / np.maximum(np.linalg.norm(N, axis=1, keepdims=True), 1e-9) * 127).round(), np.zeros(len(N))].astype(np.int8)


def small_uv(UV):
    """Texture coordinates in four bytes, a sixteenth of a pixel out at most, where they stay inside the picture."""
    if UV.min() < 0 or UV.max() > 1:
        return UV.astype(np.float32), "VEC2", 34962
    return (UV * 65535).round().astype(np.uint16), "VEC2", 34962, True


class Glb:
    def __init__(self):
        self.bin, self.views, self.acc = bytearray(), [], []

    def view(self, raw, target=None):
        self.bin += b"\0" * (-len(self.bin) % 4)
        v = {"buffer": 0, "byteOffset": len(self.bin), "byteLength": len(raw)}
        if target:
            v["target"] = target
        self.bin += raw
        self.views.append(v)
        return len(self.views) - 1

    def add(self, a, kind, target=None, norm=False, bounds=False):
        ct = {"float32": 5126, "uint8": 5121, "uint16": 5123, "int8": 5120}[a.dtype.name]
        o = {"bufferView": self.view(a.tobytes(), target), "componentType": ct, "count": len(a), "type": kind}
        if kind == "VEC3" and a.dtype == np.int8:             # vertices start on four bytes: the fourth is padding
            self.views[o["bufferView"]]["byteStride"] = 4
        if norm:
            o["normalized"] = True
        if bounds:
            o["min"], o["max"] = np.atleast_2d(a.min(0)).ravel().tolist(), np.atleast_2d(a.max(0)).ravel().tolist()
        self.acc.append(o)
        return len(self.acc) - 1

    def prim(self, V, N, UV, W, F, mat, C=None):
        assert len(V) < 65536
        J, Q = pack_weights(W)
        at = {"POSITION": self.add(V.astype(np.float32), "VEC3", 34962, bounds=True), "NORMAL": self.add(small_normals(N), "VEC3", 34962, norm=True),
              "TEXCOORD_0": self.add(*small_uv(UV)), "JOINTS_0": self.add(J, "VEC4", 34962),
              "WEIGHTS_0": self.add(Q, "VEC4", 34962, norm=True)}
        if C is not None:                                     # fold shading, read by three as a linear multiplier
            rgba = np.c_[np.repeat(np.clip(C, 0, 1)[:, None], 3, 1), np.ones(len(C))]
            at["COLOR_0"] = self.add((rgba * 255).round().astype(np.uint8), "VEC4", 34962, norm=True)
        return {"attributes": at, "indices": self.add(F.astype(np.uint16).ravel(), "SCALAR", 34963), "material": mat}


def jpeg(img):
    b = io.BytesIO()
    Image.fromarray(img).save(b, "JPEG", quality=88, optimize=True, subsampling=0)
    return b.getvalue()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--base", default=str(OUT), help="GLB whose skeleton and clips are kept")
    ap.add_argument("--out", default=str(OUT))
    ap.add_argument("--heroes", type=int, default=N_HEROES)
    a = ap.parse_args()
    old, bufs = GR.read(a.base)[:2]
    names, heads = read_rig(old, bufs)
    g, copied = Glb(), {}

    def copy(i):
        if i not in copied:
            src = old["accessors"][i]
            bv = old["bufferViews"][src["bufferView"]]
            o = bv.get("byteOffset", 0)
            g.acc.append(dict(src, bufferView=g.view(bytes(bufs[bv["buffer"]][o:o + bv["byteLength"]]))))
            copied[i] = len(g.acc) - 1
        return copied[i]

    joints = old["skins"][0]["joints"]
    rig = [i for i, n in enumerate(old["nodes"]) if "mesh" not in n]
    ren = {o: i for i, o in enumerate(rig)}
    nodes = []
    for i in rig:
        n = dict(old["nodes"][i])
        if "children" in n:
            n["children"] = [ren[c] for c in n["children"] if c in ren]
        nodes.append(n)
    child = {c for n in nodes for c in n.get("children", [])}
    roots = [i for i in range(len(nodes)) if i not in child]
    pbr = lambda r: {"baseColorFactor": [1, 1, 1, 1], "metallicFactor": 0, "roughnessFactor": r}  # noqa: E731
    materials = [{"name": "kit_" + k, "pbrMetallicRoughness": pbr(0.85)} for k in ("jersey", "shorts", "socks")]
    images, textures, meshes, stats = [], [], [], []
    for v in range(a.heroes):
        for lod, (parts, tex) in enumerate(build_hero(v, names, heads)):
            tag = f"_lod{lod}" if lod else ""
            images.append({"name": f"skin_v{v}{tag}", "mimeType": "image/jpeg", "bufferView": g.view(jpeg(tex))})
            textures.append({"source": len(images) - 1})
            skin_mat = len(materials)
            t = {"baseColorTexture": {"index": len(textures) - 1}}
            materials += [{"name": f"skin_v{v}{tag}", "extras": {"source": f"meshy/hero/{LOOKS[v][0]}/v{v}"}, "pbrMetallicRoughness": dict(pbr(0.62), **t)},
                          {"name": f"boots_v{v}{tag}", "pbrMetallicRoughness": dict(pbr(0.5), **t)}]
            tri = 0
            for p in parts:
                V, N, W, F = p.V, p.N, p.W, p.F
                if p.region == HF.JERSEY:
                    pick, F, UV = jersey_uv(V, F, V[:, 1].max(), V[:, 1].min())
                    V, N, W, C, mat = V[pick], N[pick], W[pick], HF.kit_shade(p)[pick], 0
                elif p.region in (HF.SHORTS, HF.SOCKS):
                    UV, C, mat = HF.kit_uv(p), HF.kit_shade(p), 1 if p.region == HF.SHORTS else 2
                else:
                    UV, C, mat = p.UV, None, skin_mat + (p.region == HF.BOOTS)
                meshes.append({"name": f"v{v}_{PART[p.region]}{tag}", "primitives": [g.prim(V, N, UV, W, F, mat, C)]})
                tri += len(F)
            stats.append(tri)
        print(f"hero v{v}: triangles per level {stats[-len(LEVELS):]}", flush=True)
    for i, m in enumerate(meshes):
        roots.append(len(nodes))
        nodes.append({"name": m["name"], "mesh": i, "skin": 0})
    skin = {"joints": [ren[j] for j in joints], "inverseBindMatrices": copy(old["skins"][0]["inverseBindMatrices"])}
    if "skeleton" in old["skins"][0]:
        skin["skeleton"] = ren[old["skins"][0]["skeleton"]]
    anims = [{"name": an["name"], "samplers": [dict(s, input=copy(s["input"]), output=copy(s["output"])) for s in an["samplers"]],
              "channels": [dict(c, target=dict(c["target"], node=ren[c["target"]["node"]])) for c in an["channels"]]} for an in old["animations"]]
    doc = {"asset": {"version": "2.0", "generator": "aussies_rules_3d/tools/build_sforge_players.py",
                     "extras": {"licence": "LicenseRef-Owned-Meshy", "heroes": ["%s/v%d" % LOOKS[v] for v in range(a.heroes)],
                                "ai_generated_not_scan": True, "no_real_likeness": True}},
           "scene": 0, "scenes": [{"name": "Root Scene", "nodes": roots}], "nodes": nodes, "meshes": meshes, "skins": [skin],
           "materials": materials, "images": images, "textures": textures, "accessors": g.acc, "bufferViews": g.views, "animations": anims}
    g.bin += b"\0" * (-len(g.bin) % 4)
    doc["extensionsUsed"] = doc["extensionsRequired"] = ["KHR_mesh_quantization"]
    doc["buffers"] = [{"byteLength": len(g.bin)}]
    js = json.dumps(doc, separators=(",", ":")).encode()
    js += b" " * (-len(js) % 4)
    blob = struct.pack("<III", 0x46546C67, 2, 28 + len(js) + len(g.bin)) + struct.pack("<II", len(js), 0x4E4F534A) + js \
        + struct.pack("<II", len(g.bin), 0x004E4942) + bytes(g.bin)
    Path(a.out).write_bytes(blob)
    print(f"wrote {a.out}: {len(blob) / 1e6:.2f} MB, sha256 {hashlib.sha256(blob).hexdigest()}")


if __name__ == "__main__":
    main()
