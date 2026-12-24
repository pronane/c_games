#!/usr/bin/env python3
"""Build assets/hurler_squad.glb from the six Meshy hurlers stored in Sprite Forge.

The heroes (sprite_forge/library_owned/src/meshy/hero/hurling/v0..v5) are fitted to the skeleton the game already
uses, so every clip, contact time and simulation result stays the same; only what is drawn changes.  The generic work
is in sprite_forge/sforge/herofit.py.  Skeleton and clips are copied from the previous squad file.

    python3 tools/build_meshy_squad.py            # writes assets/hurler_squad.glb + .parts

Needs the Sprite Forge Python packages (numpy, scipy, opencv, pyfqmr, xatlas).
Looks: 0-8 outfield, 9 goalkeeper, 10 referee, 11 umpire.  Parts per look: body (boots, helmet shell, hurley),
skin (skin and hair), kit, hair (faceguard and strap: thin, so it is dropped with distance).
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import struct
import sys

import cv2
import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
GAME = os.path.dirname(HERE)
SF = os.path.join(os.path.dirname(GAME), "sprite_forge")
sys.path[:0] = [SF, HERE]

import gen_hurler_squad as OLD  # noqa: E402  (bind pose, joint order, equipment colours)
from sforge import gltfread as GR  # noqa: E402
from sforge import herofit as HF  # noqa: E402

HEROES = os.path.join(SF, "library_owned", "src", "meshy", "hero", "hurling")
OUT = os.path.join(GAME, "assets", "hurler_squad.glb")
BIND = {k: np.array(v, float) for k, v in OLD.BIND.items()}
IDX = OLD.IDX
# mixamo joint -> game joint
TO_GAME = {"Hips": "hips", "Spine": "spine", "Spine1": "chest", "Spine2": "chest", "Neck": "neck", "Head": "head",
           "HeadTop_End": "head", "headfront": "head", "LeftShoulder": "chest", "RightShoulder": "chest"}
for _s, _S in (("L", "Left"), ("R", "Right")):
    TO_GAME.update({_S + "Arm": _s + "_arm", _S + "ForeArm": _s + "_fore", _S + "Hand": _s + "_hand",
                    _S + "HandMiddle4": _s + "_hand", _S + "UpLeg": _s + "_thigh", _S + "Leg": _s + "_shin",
                    _S + "Foot": _s + "_foot", _S + "ToeBase": _s + "_foot", _S + "Toe_End": _s + "_foot"})
# look -> hero.  Three heroes are used twice; helmet, faceguard and grip colours differ.
LOOK_HERO = [0, 1, 2, 3, 4, 5, 0, 3, 4, 1, 3, 0]
TEX = 1024


def main_weights(W, bones):
    G = np.zeros((len(W), len(OLD.NAMES)))
    for i, b in enumerate(bones):
        G[:, IDX[TO_GAME[b]]] += W[:, i]
    return G


def pack_weights(W):
    top = np.argsort(-W, 1, kind="stable")[:, :4]
    w = np.take_along_axis(W, top, 1)
    w /= w.sum(1, keepdims=True)
    q = np.floor(w * 255).astype(int)
    q[:, 0] += 255 - q.sum(1)
    top[q == 0] = 0
    return top.astype(np.uint8), q.astype(np.uint8)


def hurley(tb, wood, grip):
    d, h0 = np.array(OLD.HURLEY_D), BIND["hurley"]
    face = np.array([0.0, 0.0, 1.0])                          # flat of the bas looks forward
    across = np.cross(d, face)
    t = np.array([-0.075, -0.062, 0.0, 0.25, 0.44, 0.54, 0.61, 0.67, 0.715, 0.74])
    wide = np.array([0.017, 0.014, 0.0135, 0.0145, 0.019, 0.030, 0.048, 0.061, 0.056, 0.032])   # 12 cm bas; the rules allow 13
    thick = np.array([0.013, 0.011, 0.0105, 0.010, 0.009, 0.0085, 0.0075, 0.0065, 0.006, 0.004])
    bend = np.array([0, 0, 0, 0, 0.002, 0.007, 0.016, 0.025, 0.030, 0.033])
    path = h0 + d * t[:, None] + across * bend[:, None]
    grain = np.outer(0.95 + 0.05 * np.sin(np.arange(len(t)) * 2.1), wood)
    tb.tube(path, wide, thick, grain, "hurley", 10, up=face)
    g = np.linspace(-0.070, 0.17, 15)
    tb.tube(h0 + d * g[:, None], 0.0165 + 0.0012 * (np.arange(15) % 2), 0.0140 + 0.0012 * (np.arange(15) % 2), grip, "hurley", 8, up=face)
    for a in (0.60, 0.665):                                   # the metal bands round the bas
        k = np.interp([a, a + 0.012], t, wide) + 0.0012
        c = h0 + d * np.array([[a], [a + 0.012]]) + across * np.interp([a, a + 0.012], t, bend)[:, None]
        tb.tube(c, k, np.interp([a, a + 0.012], t, thick) + 0.0012, (0.62, 0.64, 0.66), "hurley", 10, up=face)


def helmet(head_V, shell_col, cage_col, bars=5):
    """A hurling helmet: close to the head, no peak (a peak reads as a batting helmet), a raised band over the crown and one
    each side, vent slots between them, and a full steel cage fixed to the outside of the shell from brow to chin.
    -> (shell, cage, tuck): tuck(P) -> (points drawn in under the shell, mask of the ones it hides)."""
    top = head_V[:, 1].max()
    crown = head_V[head_V[:, 1] > top - 0.13]
    c = np.array([0.0, top - 0.115, (crown[:, 2].max() + crown[:, 2].min()) / 2])
    A, E = 48, 13
    az = np.arange(A) * 2 * np.pi / A                         # 0 = front
    # big hair is flattened, so the shell is the size of a head
    size = np.array([0.090, 0.112, 0.108])
    X = head_V - c
    rad = np.linalg.norm(X, axis=1)
    D = X / np.maximum(rad[:, None], 1e-9)
    ell = lambda d: 1 / np.linalg.norm(d / size, axis=-1)  # noqa: E731
    rad = np.minimum(rad, ell(D))
    f, sd = np.clip(np.cos(az), 0, 1) ** 1.5, np.abs(np.sin(az)) ** 3
    rim = np.radians(20 * f - 36 * sd - 30 * np.clip(-np.cos(az), 0, 1))         # brow, ears, nape
    t = np.linspace(0, 1, E)
    el = rim[None] + (np.pi / 2 - 0.02 - rim[None]) * t[:, None]
    ray = lambda a, e: np.stack([np.cos(e) * np.sin(a), np.sin(e), np.cos(e) * np.cos(a)], -1)  # noqa: E731
    dirs = ray(np.broadcast_to(az, el.shape), el)
    up = D[:, 1] > -0.65
    cosd = dirs.reshape(-1, 3) @ D[up].T
    R = np.where(cosd > np.cos(np.radians(10)), rad[up][None], 0).max(1).reshape(E, A)
    R[R == 0] = np.median(rad[up])
    R = np.maximum(R, 0.93 * ell(dirs))
    for _ in range(4):
        R = 0.5 * R + 0.25 * (np.roll(R, 1, 1) + np.roll(R, -1, 1))
        R[1:-1] = 0.5 * R[1:-1] + 0.25 * (R[2:] + R[:-2])
    R = (R + R[:, (-np.arange(A)) % A]) / 2 + 0.009
    P = c + dirs * R[..., None]
    band = np.abs(P[..., 0])                                  # metres from the middle line
    raised = np.clip((0.021 - band) / 0.004, 0, 1) + np.clip((0.011 - np.abs(band - 0.062)) / 0.004, 0, 1)
    raised *= np.clip(t / 0.12, 0, 1)[:, None]
    P = P + dirs * (0.0045 * np.clip(raised, 0, 1))[..., None]
    lip = c + dirs[0] * (R[0] - 0.013)[:, None]
    V = np.concatenate([lip, P.reshape(-1, 3), [c + [0, R[-1].mean() + 0.0045, 0]]])
    F = []
    for i in range(E):
        for j in range(A):
            a, b = i * A + j, i * A + (j + 1) % A
            F += [(a, b, a + A), (b, b + A, a + A)]
    F += [(E * A + j, E * A + (j + 1) % A, len(V) - 1) for j in range(A)]
    F = np.array(F)
    n = np.cross(V[F[:, 1]] - V[F[:, 0]], V[F[:, 2]] - V[F[:, 0]])
    if (n * (V[F].mean(1) - c)).sum() < 0:
        F = F[:, ::-1]
    shell_col = np.asarray(shell_col, float)
    col = np.tile(shell_col, (len(V), 1))
    col[A:-1] *= (0.80 + 0.20 * np.clip(raised, 0, 1)).reshape(-1, 1)
    col[:A] = 0.06
    tb = HF.Tubes()
    tb.add(V, F, np.clip(col, 0, 1), "head")

    def on(a, e, out):
        """Point `out` metres off the shell at azimuth a, elevation e (radians)."""
        a, e = np.broadcast_arrays(np.asarray(a, float), np.asarray(e, float))
        r0 = np.interp(a, np.r_[az, 2 * np.pi], np.r_[rim, rim[0]], period=2 * np.pi)
        v = np.clip((e - r0) / (np.pi / 2 - 0.02 - r0), 0, 1) * (E - 1)
        u = (a % (2 * np.pi)) / (2 * np.pi) * A
        i, j = np.minimum(v.astype(int), E - 2), u.astype(int) % A
        fi, fj, k = v - i, u - u.astype(int), (j + 1) % A
        r = (R[i, j] * (1 - fi) + R[i + 1, j] * fi) * (1 - fj) + (R[i, k] * (1 - fi) + R[i + 1, k] * fi) * fj
        return c + ray(a, e) * (r + out)[..., None]

    vent = (0.045, 0.045, 0.05)
    for s in (-1, 1):
        for q in (0.10, 0.36, 0.62):                          # slots along the groove each side of the middle band
            z = np.linspace(q - 0.09, q + 0.09, 5) * np.pi    # over the crown, front to back
            d = np.stack([np.full(5, s * 0.33), np.sin(z * 0.92 + 0.35), np.cos(z * 0.92 + 0.35)], 1)
            d /= np.linalg.norm(d, axis=1, keepdims=True)
            path = on(np.arctan2(d[:, 0], d[:, 2]), np.arcsin(d[:, 1]), 0.0)
            tb.tube(path, 0.0052, 0.0016, vent, "head", 6, up=d[2])
        for a in (1.05, 1.55, 2.05):                          # and three upright ones above the ear
            tb.tube(on(s * a, np.linspace(0.10, 0.42, 4), 0.0), 0.0050, 0.0016, vent, "head", 6, up=ray(np.array(s * a), np.array(0.2)))
    # the cage: side to side round the outside of the shell, standing off the face
    cage = HF.Tubes()
    low = head_V[:, 1].min()
    fix = rim[0] + np.radians(9)                              # the top bar is bolted across the front of the shell
    brow, chin = on(0.0, fix, 0.004)[1], c[1] - 0.135
    face = head_V[(head_V[:, 2] > c[2]) & (head_V[:, 1] > low + 0.02) & (head_V[:, 1] > chin) & (head_V[:, 1] < brow)]
    zs = on(0.0, fix, 0.004)[2]
    zf = max(face[:, 2].max() + 0.026, zs)
    half = np.abs(P[0, A // 4, 0]) + 0.004
    ang = np.linspace(-1.50, 1.50, 15)

    def across(y, a):
        q = np.clip((brow - y) / (brow - chin), 0, 1)
        w = 1.0 - 0.30 * q ** 2.2                             # narrows to the chin
        k = np.clip(q / 0.30, 0, 1)
        front = zs + (zf - zs) * k * k * (3 - 2 * k)          # on the shell at the brow, then out past the nose
        z = c[2] + (front - c[2]) * (1.0 - 0.10 * q ** 3) * np.cos(a)
        return np.stack(np.broadcast_arrays(half * w * np.sin(a), y, z), -1)

    for i, y in enumerate(np.linspace(brow, chin, bars)):
        thick = 0.0032 if i in (0, bars - 1) else 0.0026
        cage.tube(across(y, ang if i < bars - 1 else ang * 0.75), thick, thick, cage_col, "head", 5, up=(0, 1, 0), cap=False)
    for a in (-1.12, -0.68, -0.23, 0.23, 0.68, 1.12):
        cage.tube(across(np.linspace(brow, chin, 7), np.full(7, a)), 0.0024, 0.0024, cage_col, "head", 5, cap=False)
    for s in (-1, 1):                                         # the back edge of the cage, the fixing at the temple, and the chin strap
        p = across(np.array([brow, brow - 0.03]), np.full(2, s * 1.50))
        cage.tube(across(np.linspace(brow, brow + (chin - brow) * (bars - 2) / (bars - 1), 6), np.full(6, s * 1.46)), 0.0028, 0.0028, cage_col, "head", 5, cap=False)
        tb.tube(p, 0.009, 0.004, (0.07, 0.07, 0.08), "head", 6, up=(1, 0, 0))
        a0, a1 = np.array([s * half * 0.93, c[1] - 0.055, c[2] + 0.01]), np.array([s * 0.030, chin - 0.004, c[2] + 0.075])
        cage.tube(np.stack([a0 + (a1 - a0) * q for q in (0, 0.5, 1)]), 0.0060, 0.0018, (0.07, 0.07, 0.08), "head", 4, up=(1, 0, 0), cap=False)

    def tuck(Q):
        X = Q - c
        r = np.linalg.norm(X, axis=1)
        d = X / np.maximum(r[:, None], 1e-9)
        e, a = np.arcsin(np.clip(d[:, 1], -1, 1)), np.arctan2(d[:, 0], d[:, 2])
        lim = np.interp(a, np.r_[az, 2 * np.pi], np.r_[rim, rim[0]], period=2 * np.pi)
        inner = np.linalg.norm(on(a, e, -0.006) - c, axis=1)
        w = np.clip((e - lim + 0.22) / 0.16, 0, 1) * (Q[:, 1] > BIND["head"][1])   # eased in just below the rim
        return c + d * np.where(r > inner, r + (inner - r) * w, r)[:, None], (e > lim + 0.16) & (Q[:, 1] > BIND["head"][1])

    return tb, cage, tuck


def build_hero(v):
    h = HF.load_hero(os.path.join(HEROES, f"v{v}", "rigged.glb"))
    st = HF.split_regions(h)
    skin = HF.reduce_region(st, HF.SKIN, 15000, 0.52)
    kit = [HF.reduce_region(st, r, n) for r, n in ((HF.JERSEY, 7000), (HF.SHORTS, 3200), (HF.SOCKS, 2200))]
    boots = HF.reduce_region(st, HF.BOOTS, 2200)
    (skin, boots), tex = HF.bake_skin(st, h.image, [skin, boots], TEX, head_y=h.heads["Neck"][1] + 0.01)
    pose = HF.Conform(h, st, BIND)
    for p in [skin, boots] + kit:
        p.V, p.N = pose(p.V, p.N, p.W)
    hi = {b: i for i, b in enumerate(h.bones)}
    fingers, normals, labels = {}, {}, {}
    for S, sd, x in (("Left", "L", -1.0), ("Right", "R", 1.0)):
        inh = skin.W[:, hi[S + "Hand"]] + skin.W[:, hi[S + "HandMiddle4"]] > 0.5
        wrist, d = BIND[sd + "_hand"], np.array(OLD.ARM_DIR[sd])
        hint = np.array([x, 0, 0.2])
        if sd == "R":                                         # the hurley hand
            skin.V, normals[sd] = HF.seat_grip(skin.V, inh, wrist, d, hint)
        else:
            normals[sd] = HF.palm_normal(skin.V, inh, wrist, d, hint)
        # weld first: UV seams would otherwise split fingers into loose pieces
        _, one, inv = np.unique(np.round(skin.V, 5), axis=0, return_index=True, return_inverse=True)
        inv = inv.ravel()
        lab, fingers[sd] = HF.find_fingers(skin.V[one], inv[skin.F], inh[one], wrist, d, normals[sd], np.array([0, 0, 1.0]))
        labels[sd] = lab[inv]
    extra = HF.detail_skeleton(BIND, fingers, normals)
    names = OLD.NAMES + [e[0] for e in extra]
    for p in [skin, boots] + kit:
        on = p is skin
        p.W = HF.detail_weights(p.V, main_weights(p.W, h.bones), names, BIND, fingers if on else None, labels if on else None)
    lift = min(p.V[:, 1].min() for p in [boots])              # soles on the turf
    boots.V[:, 1] -= lift * np.clip((0.10 - boots.V[:, 1]) / 0.10, 0, 1)
    return {"skin": skin, "boots": boots, "kit": kit, "tex": tex, "extra": extra}


class Glb:
    def __init__(self):
        self.bin, self.views, self.acc = bytearray(), [], []

    def view(self, raw, target=None):
        while len(self.bin) % 4:
            self.bin.append(0)
        v = {"buffer": 0, "byteOffset": len(self.bin), "byteLength": len(raw)}
        if target:
            v["target"] = target
        self.bin += raw
        self.views.append(v)
        return len(self.views) - 1

    def add(self, a, kind, target=None, norm=False, bounds=False):
        ct = {"float32": 5126, "uint8": 5121, "uint16": 5123}[a.dtype.name]
        o = {"bufferView": self.view(a.tobytes(), target), "componentType": ct, "count": len(a), "type": kind}
        if norm:
            o["normalized"] = True
        if bounds:
            o["min"], o["max"] = (np.atleast_2d(a.min(0)).ravel().tolist(), np.atleast_2d(a.max(0)).ravel().tolist())
        self.acc.append(o)
        return len(self.acc) - 1

    def prim(self, V, N, UV, C, J, W, F, mat):
        assert len(V) < 65536
        f = np.float32
        C = np.c_[np.clip(C, 0, 1), np.ones(len(C))]
        at = {"POSITION": self.add(V.astype(f), "VEC3", 34962, bounds=True), "NORMAL": self.add(N.astype(f), "VEC3", 34962),
              "TEXCOORD_0": self.add(UV.astype(f), "VEC2", 34962, bounds=True),
              "COLOR_0": self.add((C * 255).round().astype(np.uint8), "VEC4", 34962, norm=True),
              "JOINTS_0": self.add(J.astype(np.uint8), "VEC4", 34962), "WEIGHTS_0": self.add(W.astype(np.uint8), "VEC4", 34962, norm=True)}
        return {"attributes": at, "indices": self.add(F.astype(np.uint16).ravel(), "SCALAR", 34963), "material": mat}


def png(img):
    """Palette PNG: a third of the size of RGB and loaded by every raylib build (JPEG is not, see #1049)."""
    from PIL import Image
    import io
    q = Image.fromarray(img).quantize(256, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.FLOYDSTEINBERG)
    b = io.BytesIO()
    q.save(b, "PNG", optimize=True)
    return b.getvalue()


def shared_skeleton(heroes):
    """Hands differ a little between players but the squad shares one skeleton: average the finger joints and move each
    player's fingers onto them (a few millimetres)."""
    hs = list(heroes.values())
    out = []
    for i, (name, parent, _, _) in enumerate(hs[0]["extra"]):
        head = np.mean([h["extra"][i][2] for h in hs], 0)
        fr = np.mean([h["extra"][i][3] for h in hs], 0)
        u, _, vt = np.linalg.svd(fr)
        out.append((name, parent, head, u @ vt))
    n0 = len(OLD.NAMES)
    for h in hs:
        W = h["skin"].W
        A = np.zeros_like(h["skin"].V)
        for i, (name, _, head, fr) in enumerate(out):
            if "_f" in name and name[2] == "f" and name[3].isdigit():
                p0, f0 = h["extra"][i][2], h["extra"][i][3]
                w = W[:, n0 + i:n0 + i + 1]
                A += w * ((h["skin"].V - p0) @ (fr @ f0.T).T + head - h["skin"].V)
        h["skin"].V = h["skin"].V + A
    return out


def hurling_clips_credit():
    from hurling_clips import CMU_CREDIT
    return CMU_CREDIT


def read_clips(doc, bufs):
    """clip name -> (local rotations (n, 18, 4), hips positions, frames per second) of a squad file."""
    from hurling_clips import CF
    out = {}
    rest = np.array([BIND[k] - (BIND[CF.PARENT[k]] if CF.PARENT[k] else 0) for k in OLD.NAMES])
    for an in doc["animations"]:
        ch = {(doc["nodes"][c["target"]["node"]]["name"], c["target"]["path"]): an["samplers"][c["sampler"]] for c in an["channels"]}
        rd = lambda i: np.array(GR.accessor(doc, bufs, i), float)  # noqa: E731
        tm = rd(next(iter(ch.values()))["input"]).ravel()
        Q = np.tile([0, 0, 0, 1.0], (len(tm), len(OLD.NAMES), 1))
        for i, b in enumerate(OLD.NAMES):
            if (b, "rotation") in ch:
                Q[:, i] = rd(ch[b, "rotation"]["output"])
        H = rd(ch["hips", "translation"]["output"]) if ("hips", "translation") in ch else np.tile(rest[0], (len(tm), 1))
        out[an["name"]] = (Q, H, (len(tm) - 1) / tm[-1])
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--base", default=OUT, help="squad GLB whose skeleton and clips are kept")
    ap.add_argument("--out", default=OUT)
    ap.add_argument("--keep-clips", action="store_true", help="keep the clips of --base")
    ap.add_argument("--takes", action="store_true", help="review file: the raw Meshy takes, each as its own clip")
    ap.add_argument("--cmu", help="folder of the Carnegie Mellon takes (cmu-mocap/data), to refit the strikes and runs; without it the "
                    "ones already in assets/hurler_squad.glb are kept")
    a = ap.parse_args()
    old, bufs = GR.read(a.base)
    heroes = {v: build_hero(v) for v in sorted(set(LOOK_HERO))}
    extra = shared_skeleton(heroes)
    g = Glb()
    remap = {}

    def copy(i):
        if i not in remap:
            src = old["accessors"][i]
            bv = old["bufferViews"][src["bufferView"]]
            o = bv.get("byteOffset", 0)
            n = dict(src, bufferView=g.view(bytes(bufs[0][o:o + bv["byteLength"]])))
            g.acc.append(n)
            remap[i] = len(g.acc) - 1
        return remap[i]

    images, textures, materials = [], [], [
        {"name": "body", "pbrMetallicRoughness": {"baseColorFactor": [1, 1, 1, 1], "metallicFactor": 0, "roughnessFactor": 0.7}},
        {"name": "kit", "pbrMetallicRoughness": {"baseColorFactor": [1, 1, 1, 1], "metallicFactor": 0, "roughnessFactor": 0.85}}]
    skin_mat = {}
    for v, h in heroes.items():
        images.append({"name": f"hero_v{v}_skin", "mimeType": "image/png", "bufferView": g.view(png(h["tex"]))})
        textures.append({"source": len(images) - 1})
        skin_mat[v] = len(materials)
        materials.append({"name": f"hero_v{v}_skin", "extras": {"role": "skin", "source": f"meshy/hero/hurling/v{v}"},
                          "pbrMetallicRoughness": {"baseColorTexture": {"index": len(textures) - 1}, "metallicFactor": 0, "roughnessFactor": 0.65}})
    white = lambda n: np.ones((n, 3))  # noqa: E731
    meshes, parts, cache = [], ["# mesh look role  (0-8 outfield, 9 goalkeeper, 10 referee, 11 umpire)"], {}
    stats = []
    for look, v in enumerate(LOOK_HERO):
        h = heroes[v]
        official = look >= 10
        sk, bt = h["skin"], h["boots"]
        body, cage = HF.Tubes(), None
        hidden, skV = np.zeros(len(sk.V), bool), sk.V
        if not official:
            head = sk.V[sk.V[:, 1] > BIND["head"][1] - 0.01]
            shell = (0.94, 0.76, 0.12) if look == 9 else OLD.HELMETS[look % len(OLD.HELMETS)]
            body, cage, tuck = helmet(head, shell, OLD.CAGES[look % 3], bars=5 + look % 2)
            skV, hidden = tuck(sk.V)
            hurley(body, (0.80, 0.64, 0.39), OLD.GRIPS[look % len(OLD.GRIPS)])
        prims = {}
        # body: boots, helmet, hurley.  Boots keep their baked colour as vertex colour so the part needs no texture.
        lum = HF.sample(h["tex"], bt.UV) @ [0.3, 0.59, 0.11]
        bc = np.repeat(np.clip(lum, 0.05, 0.9)[:, None], 3, 1)   # neutral: the sheet's own sock colour bleeds in here
        J, W = pack_weights(bt.W)
        V, N, F, C = bt.V, bt.N, bt.F, bc
        if body.n:
            v2, n2, f2, c2, b2 = body.arrays()
            j2 = np.zeros((len(v2), 4), np.uint8)
            j2[:, 0] = [IDX[b] for b in b2]
            w2 = np.zeros((len(v2), 4), np.uint8)
            w2[:, 0] = 255
            F = np.concatenate([F, f2 + len(V)])
            V, N, C, J, W = (np.concatenate(x) for x in ((V, v2), (N, n2), (C, c2), (J, j2), (W, w2)))
        prims["body"] = g.prim(V, N, np.full((len(V), 2), 0.5), C, J, W, F, 0)
        # skin
        ks = (v, look == 11, official)
        if ks not in cache:
            F = sk.F[~hidden[sk.F].all(1)]
            limb = None
            if look == 11:                                    # the umpire's white coat and trousers cover arms and legs
                y, x = sk.V[sk.F][:, :, 1].mean(1), np.abs(sk.V[sk.F][:, :, 0].mean(1))
                limb = ((x > 0.16) & (y > BIND["L_hand"][1] + 0.02) & (y < 1.45)) | ((y < 0.80) & (x < 0.25))
                F = sk.F[~limb]
            u, f = HF._sub(F)
            J, W = pack_weights(sk.W[u])
            cache[ks] = (g.prim(skV[u], sk.N[u], sk.UV[u], white(len(u)), J, W, f, skin_mat[v]), limb)
        prims["skin"], limb = cache[ks]
        kk = (v, look == 11)
        if kk not in cache:
            Vs, Ns, Us, Cs, Js, Ws, Fs, n = [], [], [], [], [], [], [], 0
            for p in h["kit"]:
                J, W = pack_weights(p.W)
                uv = HF.kit_uv(p)
                for lst, x in ((Vs, p.V), (Ns, p.N), (Us, uv), (Cs, np.repeat(HF.kit_shade(p)[:, None], 3, 1)), (Js, J), (Ws, W), (Fs, p.F + n)):
                    lst.append(x)
                n += len(p.V)
            if limb is not None:
                u, f = HF._sub(sk.F[limb])
                J, W = pack_weights(sk.W[u])
                vy = np.where(sk.V[u, 1] > 0.80, 0.30, 0.66)
                for lst, x in ((Vs, sk.V[u] + sk.N[u] * 0.006), (Ns, sk.N[u]), (Us, np.stack([np.full(len(u), 0.4), vy], 1)),
                               (Cs, white(len(u))), (Js, J), (Ws, W), (Fs, f + n)):
                    lst.append(x)
            cache[kk] = g.prim(*(np.concatenate(x) for x in (Vs, Ns, Us, Cs, Js, Ws, Fs)), 1)
        prims["kit"] = cache[kk]
        if cage is not None:
            v2, n2, f2, c2, b2 = cage.arrays()
            j2 = np.zeros((len(v2), 4), np.uint8)
            j2[:, 0] = [IDX[b] for b in b2]
            w2 = np.zeros((len(v2), 4), np.uint8)
            w2[:, 0] = 255
            prims["hair"] = g.prim(v2, n2, np.full((len(v2), 2), 0.5), c2, j2, w2, f2, 0)
        tri = 0
        for role, p in prims.items():
            parts.append(f"{len(meshes)} {look} {role}")
            meshes.append({"name": f"v{look}_{role}", "primitives": [p]})
            tri += g.acc[p["indices"]]["count"] // 3
        stats.append(tri)
    # skeleton and clips come from the previous file, unchanged
    joints = old["skins"][0]["joints"]
    main_nodes = set(joints[:len(OLD.NAMES)])
    keep = lambda i, n: "mesh" not in n and (i in main_nodes or i not in joints)  # noqa: E731
    skel = [dict(n) for i, n in enumerate(old["nodes"]) if keep(i, n)]
    old_ix = [i for i, n in enumerate(old["nodes"]) if keep(i, n)]
    ren = {o: i for i, o in enumerate(old_ix)}
    for n in skel:
        if "children" in n:
            n["children"] = [ren[c] for c in n["children"] if c in ren]
            if not n["children"]:
                del n["children"]
    # helper joints hang off the main ones; the main bind frames are unrotated, so a local frame is a plain difference
    at = {n["name"]: i for i, n in enumerate(skel) if "name" in n}
    ibm = np.array(GR.accessor(old, bufs, old["skins"][0]["inverseBindMatrices"]), np.float32).reshape(-1, 16)[:len(OLD.NAMES)]
    world = {k: (np.linalg.inv(m.T)[:3, 3], np.linalg.inv(m.T)[:3, :3]) for k, m in zip(OLD.NAMES, ibm.reshape(-1, 4, 4))}
    mats = [m for m in ibm.reshape(-1, 4, 4)]
    order = [ren[j] for j in joints[:len(OLD.NAMES)]]
    from scipy.spatial.transform import Rotation
    for name, parent, head, fr in extra:
        pt, pr = world[parent]
        q = Rotation.from_matrix(pr.T @ fr).as_quat()
        skel.append({"name": name, "translation": (pr.T @ (head - pt)).tolist(), "rotation": q.tolist()})
        skel[at[parent]].setdefault("children", []).append(len(skel) - 1)
        at[name] = len(skel) - 1
        order.append(len(skel) - 1)
        world[name] = (head, fr)
        m = np.eye(4)
        m[:3, :3], m[:3, 3] = fr.T, -fr.T @ head
        mats.append(m.T.astype(np.float32))
    nodes = skel + [{"name": m["name"], "mesh": i, "skin": 0} for i, m in enumerate(meshes)]
    child = {c for n in skel for c in n.get("children", [])}
    roots = [i for i in range(len(skel)) if i not in child] + list(range(len(skel), len(nodes)))
    skin = dict(old["skins"][0], joints=order, inverseBindMatrices=g.add(np.stack(mats).reshape(-1, 16).astype(np.float32), "MAT4"))
    if "skeleton" in skin:
        skin["skeleton"] = ren[skin["skeleton"]]
    anims = []
    clips = {an["name"]: None for an in old["animations"]}
    if not a.keep_clips:
        import hurling_clips
        shipped = None if a.cmu or a.takes else read_clips(*GR.read(OUT)[:2])
        clips.update(hurling_clips.build(BIND, only=a.takes, old=read_clips(old, bufs), cmu=a.cmu, shipped=shipped))
    for an in old["animations"]:
        if clips[an["name"]] is None:
            anims.append({"name": an["name"], "samplers": [dict(s, input=copy(s["input"]), output=copy(s["output"])) for s in an["samplers"]],
                          "channels": [dict(c, target=dict(c["target"], node=ren[c["target"]["node"]])) for c in an["channels"]]})
    for name, c in clips.items():
        if c is None:
            continue
        Q, T, fps = c
        tm = g.add((np.arange(len(Q)) / fps).astype(np.float32), "SCALAR", bounds=True)
        sm = [{"input": tm, "output": g.add(T.astype(np.float32), "VEC3"), "interpolation": "LINEAR"}]
        cs = [{"sampler": 0, "target": {"node": at["hips"], "path": "translation"}}]
        for k, bone in enumerate(OLD.NAMES):
            sm.append({"input": tm, "output": g.add(Q[:, k].astype(np.float32), "VEC4"), "interpolation": "LINEAR"})
            cs.append({"sampler": len(sm) - 1, "target": {"node": at[bone], "path": "rotation"}})
        anims.append({"name": name, "samplers": sm, "channels": cs})
    if not a.takes:
        o = [an["name"] for an in old["animations"]]
        anims.sort(key=lambda x: o.index(x["name"]))
    doc = {"asset": {"version": "2.0", "generator": "Hurling_3d/tools/build_meshy_squad.py",
                     "extras": {"licence": "LicenseRef-Owned-Meshy", "heroes": [f"hurling/v{v}" for v in heroes],
                                "motion_credit": hurling_clips_credit(), "ai_generated_not_scan": True, "no_real_likeness": True}},
           "scene": 0, "scenes": [{"nodes": roots}], "nodes": nodes, "meshes": meshes, "skins": [skin], "materials": materials,
           "images": images, "textures": textures, "accessors": g.acc, "bufferViews": g.views, "animations": anims}
    while len(g.bin) % 4:
        g.bin.append(0)
    doc["buffers"] = [{"byteLength": len(g.bin)}]
    js = json.dumps(doc, separators=(",", ":")).encode()
    js += b" " * (-len(js) % 4)
    blob = struct.pack("<III", 0x46546C67, 2, 28 + len(js) + len(g.bin)) + struct.pack("<II", len(js), 0x4E4F534A) + js \
        + struct.pack("<II", len(g.bin), 0x004E4942) + bytes(g.bin)
    with open(a.out, "wb") as f:
        f.write(blob)
    with open(a.out[:-4] + ".parts", "w") as f:
        f.write("\n".join(parts) + "\n")
    print("wrote %s: %.2f MB, triangles per look %s, textures %.2f MB, sha256 %s" % (
        a.out, len(blob) / 1e6, stats, sum(g.views[i["bufferView"]]["byteLength"] for i in images) / 1e6, hashlib.sha256(blob).hexdigest()[:16]))


if __name__ == "__main__":
    main()
