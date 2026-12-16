#!/usr/bin/env python3
"""Build multi-look PBR Hurling squad rig (hurler_squad.glb + hurler_squad.parts)
and textured kit + PBR normal/roughness/AO maps using only Python stdlib."""
import json
import math
import os
import struct
import zlib

NAMES = [
    "hips", "spine", "chest", "neck", "head",
    "L_arm", "L_fore", "L_hand",
    "L_thigh", "L_shin", "L_foot",
    "R_arm", "R_fore", "R_hand",
    "R_thigh", "R_shin", "R_foot",
    "hurley",
]
IDX = {n: i for i, n in enumerate(NAMES)}

# Bind positions matching gen_hurling_assets.py
BIND = {
    "hips": (0.0, 0.95, 0.0),
    "spine": (0.0, 1.08, 0.0),
    "chest": (0.0, 1.25, 0.0),
    "neck": (0.0, 1.48, 0.0),
    "head": (0.0, 1.55, 0.0),
}
s18 = math.sin(math.radians(18.0))
c18 = math.cos(math.radians(18.0))
ARM_DIR = {"L": (s18, -c18, 0.0), "R": (-s18, -c18, 0.0)}
for side, sx in (("L", 1.0), ("R", -1.0)):
    sh = (0.21 * sx, 1.40, 0.0)
    dx, dy, dz = ARM_DIR[side]
    el = (sh[0] + dx * 0.29, sh[1] + dy * 0.29, sh[2] + dz * 0.29)
    wr = (el[0] + dx * 0.26, el[1] + dy * 0.26, el[2] + dz * 0.26)
    BIND[side + "_arm"] = sh
    BIND[side + "_fore"] = el
    BIND[side + "_hand"] = wr
    BIND[side + "_thigh"] = (0.09 * sx, 0.92, 0.0)
    BIND[side + "_shin"] = (0.09 * sx, 0.50, 0.0)
    BIND[side + "_foot"] = (0.09 * sx, 0.08, 0.0)
BIND["hurley"] = BIND["R_hand"]
HURLEY_D = ARM_DIR["R"]
HURLEY_TOP, HURLEY_BAS = -0.22, 0.74


def v_add(a, b):
    return (a[0] + b[0], a[1] + b[1], a[2] + b[2])


def v_sub(a, b):
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def v_mul(a, s):
    return (a[0] * s, a[1] * s, a[2] * s)


def v_dot(a, b):
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def v_cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def v_len(a):
    return math.sqrt(v_dot(a, a))


def v_unit(a):
    l = v_len(a)
    return (a[0] / l, a[1] / l, a[2] / l) if l > 1e-9 else (0.0, 1.0, 0.0)


class SubMesh:
    def __init__(self, name, mat_idx=0):
        self.name = name
        self.mat_idx = mat_idx
        self.v = []
        self.n = []
        self.uv = []
        self.c = []
        self.j = []
        self.w = []
        self.i = []

    def add_tube(self, p0, p1, prof, color_fn, weight_fn, segs=10, up=None, uv_fn=None):
        ax = v_sub(p1, p0)
        L = v_len(ax)
        if L < 1e-6:
            return
        # Keep small, close-up PPE and kit tubes smooth without resorting to an external scan.
        segs = max(16, segs)
        a = v_mul(ax, 1.0 / L)
        if up is not None:
            u = v_unit(v_sub(up, v_mul(a, v_dot(up, a))))
        elif abs(a[2]) < 0.9:
            u = v_unit(v_cross(a, (0.0, 0.0, 1.0)))
        else:
            u = v_unit(v_cross(a, (1.0, 0.0, 0.0)))
        v = v_cross(a, u)
        base = len(self.v)
        for t, ru, rv in prof:
            for k in range(segs):
                th = 2.0 * math.pi * k / segs
                ct, st = math.cos(th), math.sin(th)
                d = v_add(v_mul(u, ct * ru), v_mul(v, st * rv))
                nn = v_unit(v_add(v_mul(u, ct / max(ru, 1e-4)), v_mul(v, st / max(rv, 1e-4))))
                pos = v_add(v_add(p0, v_mul(a, L * t)), d)
                self.v.append(pos)
                self.n.append(nn)
                self.uv.append(uv_fn(pos, t, k / float(segs)) if uv_fn else (k / float(segs), t))
                col = color_fn(t)
                self.c.append((col[0], col[1], col[2], col[3] if len(col) > 3 else 1.0))
                jw = weight_fn(t)
                jj = [b for b, _ in jw] + [0] * (4 - len(jw))
                ww = [x for _, x in jw] + [0.0] * (4 - len(jw))
                self.j.append(tuple(jj[:4]))
                self.w.append(tuple(ww[:4]))
        for r in range(len(prof) - 1):
            for k in range(segs):
                a0 = base + r * segs + k
                a1 = base + r * segs + (k + 1) % segs
                b0 = a0 + segs
                b1 = a1 + segs
                self.i.extend((a0, b0, a1, a1, b0, b1))
        for ring, flip in ((0, True), (len(prof) - 1, False)):
            t = prof[ring][0]
            ci = len(self.v)
            cen = v_add(p0, v_mul(a, L * t))
            self.v.append(cen)
            self.n.append(v_mul(a, -1.0 if flip else 1.0))
            self.uv.append(uv_fn(cen, t, 0.5) if uv_fn else (0.5, t))
            col = color_fn(t)
            self.c.append((col[0], col[1], col[2], col[3] if len(col) > 3 else 1.0))
            jw = weight_fn(t)
            self.j.append(tuple(([b for b, _ in jw] + [0] * 4)[:4]))
            self.w.append(tuple(([x for _, x in jw] + [0.0] * 4)[:4]))
            for k in range(segs):
                a0 = base + ring * segs + k
                a1 = base + ring * segs + (k + 1) % segs
                self.i.extend((ci, a1, a0) if flip else (ci, a0, a1))


def W(own, parent, child, e=0.28):
    oi = IDX[own]
    pi = IDX[parent] if parent else None
    ci = IDX[child] if child else None

    def f(t):
        out = []
        wc = 1.0
        if pi is not None and t < e:
            wp = 0.5 * (1.0 - t / e)
            out.append((pi, wp))
            wc -= wp
        if ci is not None and t > 1.0 - e:
            wn = 0.5 * (t - (1.0 - e)) / e
            out.append((ci, wn))
            wc -= wn
        return [(oi, wc)] + out

    return f


def W_fixed(bone_name):
    bi = IDX[bone_name]
    return lambda t: [(bi, 1.0)]


# UV atlas helper for kit texture (512x512):
#   v in [0.00, 0.55]: Jersey torso + sleeves (blue primary + trim collar/cuffs)
#   v in [0.55, 0.80]: Shorts (white/dark trim)
#   v in [0.80, 1.00]: Socks (primary + trim hoops)
def uv_jersey(pos, t, u_ring):
    return (0.1 + 0.8 * u_ring, 0.06 + 0.44 * max(0.0, min(1.0, (pos[1] - 0.98) / 0.50)))


def uv_shorts(pos, t, u_ring):
    return (0.1 + 0.8 * u_ring, 0.58 + 0.18 * t)


def uv_socks(pos, t, u_ring):
    return (0.1 + 0.8 * u_ring, 0.82 + 0.16 * t)


# Scan-bake target atlas: twelve non-overlapping per-look cells (4x3). Each
# cell has a head island and up to five isolated strips for neck/limbs. The
# umpire has no bare shin geometry, so its two shin slots remain unused. This
# is only a UV/material target; it contains no scan texture or scan data.
SKIN_ATLAS_COLS = 4
SKIN_ATLAS_ROWS = 3


def uv_skin_head(variant, t, u_ring):
    cell_u = 1.0 / SKIN_ATLAS_COLS
    cell_v = 1.0 / SKIN_ATLAS_ROWS
    col, row = variant % SKIN_ATLAS_COLS, variant // SKIN_ATLAS_COLS
    u0, v0 = col * cell_u, row * cell_v
    return (u0 + (0.04 + 0.92 * u_ring) * cell_u,
            v0 + (0.52 + 0.44 * t) * cell_v)


def uv_skin_strip(variant, slot, t, u_ring):
    cell_u = 1.0 / SKIN_ATLAS_COLS
    cell_v = 1.0 / SKIN_ATLAS_ROWS
    col, row = variant % SKIN_ATLAS_COLS, variant // SKIN_ATLAS_COLS
    island_col, island_row = slot % 3, slot // 3
    u0, v0 = col * cell_u, row * cell_v
    # Turn each cylindrical island so its long axis uses horizontal UV space.
    return (u0 + (0.04 + island_col * 0.31 + t * 0.29) * cell_u,
            v0 + (0.04 + island_row * 0.21 + u_ring * 0.18) * cell_v)


SKINS = [
    (0.92, 0.74, 0.62),
    (0.86, 0.66, 0.54),
    (0.80, 0.58, 0.44),
    (0.72, 0.50, 0.36),
    (0.56, 0.36, 0.25),
    (0.38, 0.24, 0.16),
    (0.89, 0.70, 0.58),
    (0.83, 0.62, 0.48),
    (0.65, 0.44, 0.31),
]
HAIRS = [
    (0.18, 0.12, 0.08),
    (0.36, 0.22, 0.12),
    (0.58, 0.42, 0.22),
    (0.10, 0.09, 0.09),
    (0.45, 0.18, 0.10),
    (0.12, 0.10, 0.09),
    (0.28, 0.18, 0.12),
    (0.50, 0.38, 0.24),
    (0.14, 0.11, 0.10),
]
HELMETS = [
    (0.92, 0.94, 0.96),
    (0.10, 0.24, 0.56),
    (0.14, 0.15, 0.18),
    (0.74, 0.14, 0.16),
    (0.92, 0.74, 0.14),
    (0.10, 0.44, 0.22),
    (0.86, 0.88, 0.92),
    (0.16, 0.32, 0.68),
    (0.22, 0.22, 0.25),
]
CAGES = [
    (0.75, 0.77, 0.80),
    (0.18, 0.19, 0.22),
    (0.82, 0.70, 0.28),
]
GRIPS = [
    (0.12, 0.12, 0.14),
    (0.92, 0.82, 0.16),
    (0.16, 0.48, 0.84),
    (0.82, 0.18, 0.18),
    (0.18, 0.62, 0.28),
    (0.94, 0.94, 0.96),
    (0.90, 0.44, 0.12),
    (0.55, 0.16, 0.30),
    (0.24, 0.70, 0.72),
]
EYES = [
    (0.24, 0.16, 0.10),
    (0.20, 0.40, 0.22),
    (0.18, 0.34, 0.56),
    (0.32, 0.22, 0.14),
    (0.36, 0.40, 0.44),
]
BOOTS = [
    (0.08, 0.08, 0.09),
    (0.88, 0.88, 0.90),
    (0.12, 0.28, 0.58),
    (0.76, 0.20, 0.16),
    (0.14, 0.14, 0.16),
]


def build_variant(v):
    """Build 6 role-tagged submeshes for variant v:
    0..8 = outfield squad looks, 9 = GK, 10 = referee, 11 = umpire."""
    is_gk = (v == 9)
    is_ref = (v == 10)
    is_ump = (v == 11)
    skin = SKINS[v % len(SKINS)]
    hair_col = HAIRS[v % len(HAIRS)]
    eye_col = EYES[v % len(EYES)]
    boot_col = BOOTS[v % len(BOOTS)] if not (is_ref or is_ump) else (0.07, 0.07, 0.08)
    helm_col = (0.94, 0.76, 0.12) if is_gk else HELMETS[v % len(HELMETS)]
    cage_col = CAGES[v % len(CAGES)]
    grip_col = GRIPS[v % len(GRIPS)]
    wood_col = (0.80, 0.64, 0.39)
    white_kit = (1.0, 1.0, 1.0)

    m_body = SubMesh(f"v{v}_body", mat_idx=0)
    m_skin = SubMesh(f"v{v}_skin", mat_idx=2)
    m_kit = SubMesh(f"v{v}_kit", mat_idx=1)
    m_eyes = SubMesh(f"v{v}_eyes", mat_idx=0)
    m_lashes = SubMesh(f"v{v}_lashes", mat_idx=0)
    m_brows = SubMesh(f"v{v}_brows", mat_idx=0)
    m_hair = SubMesh(f"v{v}_hair", mat_idx=0)

    # --- KIT submesh (UV-mapped to kit texture) ---
    # Torso: hips -> spine -> chest -> neck
    m_kit.add_tube(
        v_add(BIND["hips"], (0, -0.05, 0)), BIND["spine"],
        [(0, 0.16, 0.105), (0.5, 0.17, 0.11), (1, 0.16, 0.10)],
        lambda t: white_kit, W("hips", None, "spine"), 14, up=(1, 0, 0),
        uv_fn=lambda pos, t, u: uv_jersey(pos, t, u) if pos[1] > 1.00 else uv_shorts(pos, t, u),
    )
    m_kit.add_tube(
        BIND["spine"], BIND["chest"],
        [(0, 0.16, 0.10), (1, 0.172, 0.106)],
        lambda t: white_kit, W("spine", "hips", "chest"), 14, up=(1, 0, 0), uv_fn=uv_jersey,
    )
    m_kit.add_tube(
        BIND["chest"], BIND["neck"],
        [(0, 0.172, 0.106), (0.5, 0.202, 0.116), (0.9, 0.198, 0.104), (1, 0.072, 0.062)],
        lambda t: white_kit, W("chest", "spine", "neck"), 14, up=(1, 0, 0), uv_fn=uv_jersey,
    )
    # Sleeves (upper arm jersey sleeves) & shorts/socks (or umpire coat/trousers)
    for side in "LR":
        ar, fo, ha = BIND[side + "_arm"], BIND[side + "_fore"], BIND[side + "_hand"]
        d = ARM_DIR[side]
        sl_end = v_add(ar, v_mul(v_sub(fo, ar), 0.56 if not is_ump else 0.92))
        m_kit.add_tube(
            v_sub(ar, v_mul(d, 0.03)), sl_end,
            [(0, 0.064, 0.064), (0.7, 0.056, 0.056), (1, 0.050, 0.050)],
            lambda t: white_kit, W(side + "_arm", "chest", side + "_fore"), 10, up=(0, 0, 1), uv_fn=uv_jersey,
        )
        # Forearm & bare hand (or GK glove)
        skin_arm_slot = 1 if side == "L" else 2
        m_skin.add_tube(
            sl_end, ha,
            [(0, 0.046, 0.046), (1, 0.033, 0.033)],
            lambda t: skin, W(side + "_fore", side + "_arm", side + "_hand"), 9,
            up=(0, 0, 1),
            uv_fn=lambda pos, t, u, variant=v, slot=skin_arm_slot: uv_skin_strip(variant, slot, t, u),
        )
        hand_col = (0.92, 0.92, 0.94) if is_gk else ((0.16, 0.16, 0.18) if not (is_ref or is_ump) else skin)
        m_body.add_tube(
            ha, v_add(ha, v_mul(d, 0.10)),
            [(0, 0.033, 0.030), (0.5, 0.042 if is_gk else 0.038, 0.024), (1, 0.022, 0.016)],
            lambda t, hc=hand_col: hc, W_fixed(side + "_hand"), 8, up=(0, 0, 1),
        )
        # Legs: shorts upper thigh + bare knee + socks shin + boots
        th, sn, ft = BIND[side + "_thigh"], BIND[side + "_shin"], BIND[side + "_foot"]
        knee_y = 0.58 if not is_ump else 0.10
        sh_end = (th[0], th[1] - (0.20 if not is_ump else 0.42), th[2])
        m_kit.add_tube(
            v_add(th, (0, 0.03, 0)), sh_end,
            [(0, 0.088, 0.088), (0.6, 0.078, 0.078), (1, 0.070, 0.070)],
            lambda t: white_kit, W(side + "_thigh", "hips", side + "_shin"), 10, up=(0, 0, 1), uv_fn=uv_shorts,
        )
        if not is_ump:
            skin_shin_slot = 3 if side == "L" else 4
            m_skin.add_tube(
                sh_end, (sn[0], sn[1] + 0.04, sn[2]),
                [(0, 0.066, 0.066), (1, 0.056, 0.056)],
                lambda t: skin, W(side + "_thigh", "hips", side + "_shin"), 9,
                up=(0, 0, 1),
                uv_fn=lambda pos, t, u, variant=v, slot=skin_shin_slot: uv_skin_strip(variant, slot, t, u),
            )
            m_kit.add_tube(
                (sn[0], sn[1] + 0.04, sn[2]), v_add(ft, (0, 0.03, 0)),
                [(0, 0.056, 0.056), (0.5, 0.050, 0.050), (1, 0.040, 0.040)],
                lambda t: white_kit, W(side + "_shin", side + "_thigh", side + "_foot"), 9, up=(0, 0, 1), uv_fn=uv_socks,
            )
        else:
            m_kit.add_tube(
                sh_end, v_add(ft, (0, 0.03, 0)),
                [(0, 0.068, 0.068), (0.5, 0.060, 0.060), (1, 0.054, 0.054)],
                lambda t: white_kit, W(side + "_shin", side + "_thigh", side + "_foot"), 9, up=(0, 0, 1), uv_fn=uv_shorts,
            )
        m_body.add_tube(
            v_add(ft, (0, 0.02, -0.06)), v_add(ft, (0, 0.0, 0.21)),
            [(0, 0.042, 0.050), (0.6, 0.046, 0.040), (1, 0.035, 0.020)],
            lambda t: boot_col, W_fixed(side + "_foot"), 12, up=(1, 0, 0),
        )
        # Small molded cleats and contrasting lace runs add legible close-up detail.
        lace_col = (0.82, 0.82, 0.78) if sum(boot_col) < 1.0 else (0.14, 0.14, 0.16)
        for lace in range(3):
            z = 0.005 + lace * 0.035
            m_body.add_tube(
                (ft[0] - 0.024, ft[1] + 0.042, z),
                (ft[0] + 0.024, ft[1] + 0.042, z + 0.012),
                [(0, 0.0022, 0.0022), (1, 0.0022, 0.0022)],
                lambda t, lc=lace_col: lc, W_fixed(side + "_foot"), 5, up=(0, 1, 0),
            )
        for sx in (-1.0, 1.0):
            for z in (0.005, 0.095, 0.17):
                m_body.add_tube(
                    (ft[0] + sx * 0.022, ft[1] - 0.042, z),
                    (ft[0] + sx * 0.022, ft[1] - 0.022, z),
                    [(0, 0.006, 0.006), (1, 0.005, 0.005)],
                    lambda t, bc=boot_col: bc, W_fixed(side + "_foot"), 6, up=(1, 0, 0),
                )

    # Neck & head skin
    m_skin.add_tube(
        v_add(BIND["neck"], (0, -0.02, 0)), v_add(BIND["head"], (0, 0.01, 0)),
        [(0, 0.052, 0.052), (1, 0.049, 0.049)],
        lambda t: skin, W("neck", "chest", "head", 0.4), 8, up=(1, 0, 0),
        uv_fn=lambda pos, t, u, variant=v: uv_skin_strip(variant, 0, t, u),
    )
    hp = v_add(BIND["head"], (0, 0.02, 0.0))
    head_top = v_add(hp, (0, 0.19, 0.0))
    head_prof = []
    for k in range(9):
        t = k / 8.0
        s = math.sqrt(max(0.0, 1.0 - (2.0 * t - 1.0) ** 2))
        head_prof.append((t, 0.092 * s + 0.014, 0.105 * s + 0.014))
    m_skin.add_tube(
        hp, head_top, head_prof, lambda t: skin, W_fixed("head"), 12, up=(1, 0, 0),
        uv_fn=lambda pos, t, u, variant=v: uv_skin_head(variant, t, u),
    )

    # Face: eyes, lashes, brows
    for sx in (-1.0, 1.0):
        ex = hp[0] + sx * 0.034
        ey = hp[1] + 0.105
        ez = hp[2] + 0.098
        m_eyes.add_tube(
            (ex - 0.012, ey, ez), (ex + 0.012, ey, ez),
            [(0, 0.008, 0.008), (0.5, 0.011, 0.011), (1, 0.008, 0.008)],
            lambda t: eye_col, W_fixed("head"), 6, up=(0, 1, 0),
        )
        m_lashes.add_tube(
            (ex - 0.015, ey + 0.010, ez + 0.002), (ex + 0.015, ey + 0.010, ez + 0.002),
            [(0, 0.003, 0.003), (1, 0.003, 0.003)],
            lambda t: (0.06, 0.05, 0.05), W_fixed("head"), 4, up=(0, 1, 0),
        )
        brow_arc = 0.003 * ((v % 3) - 1)
        m_brows.add_tube(
            (ex - 0.018, ey + 0.022, ez + 0.003), (ex + 0.018, ey + 0.022 + brow_arc, ez + 0.003),
            [(0, 0.004, 0.004), (0.5, 0.006, 0.005), (1, 0.003, 0.004)],
            lambda t: hair_col, W_fixed("head"), 5, up=(0, 1, 0),
        )

    # Hair / Helmet + Faceguard / Official Cap
    if is_ref or is_ump:
        cap_col = (0.94, 0.94, 0.96) if is_ump else (0.12, 0.13, 0.16)
        # Hair at back/sides
        m_hair.add_tube(
            v_add(hp, (0, 0.11, -0.01)), v_add(hp, (0, 0.21, -0.01)),
            [(0, 0.100, 0.114), (0.6, 0.095, 0.108), (1, 0.035, 0.040)],
            lambda t: hair_col, W_fixed("head"), 12, up=(1, 0, 0),
        )
        if is_ump:
            # White umpire flat cap + peak
            m_hair.add_tube(
                v_add(hp, (0, 0.16, 0.0)), v_add(hp, (0, 0.225, 0.0)),
                [(0, 0.104, 0.118), (0.7, 0.098, 0.110), (1, 0.040, 0.045)],
                lambda t, cc=cap_col: cc, W_fixed("head"), 12, up=(1, 0, 0),
            )
            m_hair.add_tube(
                v_add(hp, (0, 0.162, 0.08)), v_add(hp, (0, 0.155, 0.165)),
                [(0, 0.085, 0.008), (1, 0.068, 0.006)],
                lambda t, cc=cap_col: cc, W_fixed("head"), 8, up=(1, 0, 0),
            )
    else:
        # Hurling helmet shell + ear guards + peak visor + hair tuft + steel/black/gold faceguard cage
        shell_prof = [
            (0.0, 0.108, 0.122),
            (0.35, 0.114, 0.128),
            (0.75, 0.098, 0.110),
            (1.0, 0.038, 0.042),
        ]
        m_hair.add_tube(
            v_add(hp, (0, 0.105, -0.008)), v_add(hp, (0, 0.225, -0.005)),
            shell_prof, lambda t, hc=helm_col: hc, W_fixed("head"), 14, up=(1, 0, 0),
        )
        # Peak visor
        m_hair.add_tube(
            v_add(hp, (0, 0.150, 0.08)), v_add(hp, (0, 0.142, 0.155)),
            [(0, 0.082, 0.010), (1, 0.062, 0.007)],
            lambda t, hc=helm_col: hc, W_fixed("head"), 8, up=(1, 0, 0),
        )
        # Hair nape below helmet back
        m_hair.add_tube(
            v_add(hp, (0, 0.02, -0.04)), v_add(hp, (0, 0.105, -0.04)),
            [(0, 0.068, 0.055), (1, 0.082, 0.065)],
            lambda t: hair_col, W_fixed("head"), 8, up=(1, 0, 0),
        )
        # Faceguard horizontal + vertical cage bars (varied per variant)
        bar_ys = (0.04, 0.08, 0.12) if (v % 2 == 0) else (0.045, 0.095, 0.13)
        for yy in bar_ys:
            m_hair.add_tube(
                v_add(hp, (-0.085, yy, 0.105)), v_add(hp, (0.085, yy, 0.105)),
                [(0, 0.0055, 0.0055), (1, 0.0055, 0.0055)],
                lambda t, cc=cage_col: cc, W_fixed("head"), 5,
            )
        bar_xs = (-0.048, 0.0, 0.048) if (v % 3 != 1) else (-0.06, -0.02, 0.02, 0.06)
        for xx in bar_xs:
            m_hair.add_tube(
                v_add(hp, (xx, 0.025, 0.112)), v_add(hp, (xx, 0.142, 0.112)),
                [(0, 0.005, 0.005), (1, 0.005, 0.005)],
                lambda t, cc=cage_col: cc, W_fixed("head"), 5,
            )
        # Profiled ear cups, chin strap, and rear vents make the protective helmet read as equipment.
        strap_col = (0.08, 0.08, 0.09)
        for sx in (-1.0, 1.0):
            m_hair.add_tube(
                v_add(hp, (sx * 0.082, 0.045, -0.012)),
                v_add(hp, (sx * 0.112, 0.055, 0.018)),
                [(0, 0.027, 0.021), (0.55, 0.032, 0.024), (1, 0.023, 0.019)],
                lambda t, hc=helm_col: hc, W_fixed("head"), 10, up=(0, 1, 0),
            )
            m_hair.add_tube(
                v_add(hp, (sx * 0.103, 0.036, 0.012)),
                v_add(hp, (sx * 0.040, -0.020, 0.090)),
                [(0, 0.004, 0.004), (1, 0.004, 0.004)],
                lambda t, sc=strap_col: sc, W_fixed("head"), 5, up=(0, 1, 0),
            )
        m_hair.add_tube(
            v_add(hp, (-0.040, -0.020, 0.090)), v_add(hp, (0.040, -0.020, 0.090)),
            [(0, 0.004, 0.004), (1, 0.004, 0.004)],
            lambda t, sc=strap_col: sc, W_fixed("head"), 5, up=(0, 1, 0),
        )
        for vent in (-0.035, 0.0, 0.035):
            m_hair.add_tube(
                v_add(hp, (vent - 0.009, 0.178, -0.088)),
                v_add(hp, (vent + 0.009, 0.178, -0.088)),
                [(0, 0.0025, 0.0025), (1, 0.0025, 0.0025)],
                lambda t, sc=strap_col: sc, W_fixed("head"), 4, up=(0, 1, 0),
            )

    # Hurley stick (players & GK only; omitted on referee & umpires)
    if not (is_ref or is_ump):
        h0 = BIND["hurley"]
        d = HURLEY_D
        wood_grain = lambda t, wc=wood_col: tuple(c * (0.94 + 0.06 * math.sin(t * math.pi * 18.0)) for c in wc)
        m_body.add_tube(
            v_add(h0, v_mul(d, HURLEY_TOP)), v_add(h0, v_mul(d, 0.58)),
            [(0, 0.018, 0.018), (1, 0.016, 0.016)],
            wood_grain, W_fixed("hurley"), 12, up=(0, 0, 1),
        )
        m_body.add_tube(
            v_add(h0, v_mul(d, 0.56)), v_add(h0, v_mul(d, HURLEY_BAS)),
            [(0, 0.017, 0.015), (0.4, 0.052, 0.011), (1, 0.065, 0.011)],
            wood_grain, W_fixed("hurley"), 14, up=(0, 0, 1),
        )
        grip_profile = [(i / 32.0, 0.020 + (0.0025 if i % 2 else 0.0),
                         0.020 + (0.0025 if i % 2 else 0.0)) for i in range(33)]
        m_body.add_tube(
            v_add(h0, v_mul(d, HURLEY_TOP + 0.08)), v_add(h0, v_mul(d, HURLEY_TOP + 0.25)),
            grip_profile,
            lambda t, gc=grip_col: gc, W_fixed("hurley"), 12, up=(0, 0, 1),
        )

    return [
        ("body", m_body),
        ("skin", m_skin),
        ("kit", m_kit),
        ("eyes", m_eyes),
        ("lashes", m_lashes),
        ("brows", m_brows),
        ("hair", m_hair),
    ]


class GlbWriter:
    def __init__(self, initial_bin=b""):
        self.bin = bytearray(initial_bin)
        self.bv = []
        self.acc = []

    def _pad(self):
        while len(self.bin) % 4:
            self.bin.append(0)

    def add_bytes(self, raw_bytes, count, comp_type, acc_type, target=None, min_v=None, max_v=None):
        self._pad()
        off = len(self.bin)
        self.bin.extend(raw_bytes)
        bv_idx = len(self.bv)
        bv_obj = {"buffer": 0, "byteOffset": off, "byteLength": len(raw_bytes)}
        if target is not None:
            bv_obj["target"] = target
        self.bv.append(bv_obj)
        acc_idx = len(self.acc)
        acc_obj = {
            "bufferView": bv_idx,
            "componentType": comp_type,
            "count": count,
            "type": acc_type,
        }
        if min_v is not None and max_v is not None:
            acc_obj["min"] = min_v
            acc_obj["max"] = max_v
        self.acc.append(acc_obj)
        return acc_idx

    def add_submesh(self, sm):
        pos_b = b"".join(struct.pack("<fff", *p) for p in sm.v)
        nor_b = b"".join(struct.pack("<fff", *n) for n in sm.n)
        uv_b = b"".join(struct.pack("<ff", *uv) for uv in sm.uv)
        col_b = b"".join(struct.pack("<ffff", *c) for c in sm.c)
        jnt_b = b"".join(struct.pack("<BBBB", *j) for j in sm.j)
        wgt_b = b"".join(struct.pack("<ffff", *w) for w in sm.w)
        idx_b = b"".join(struct.pack("<H", i) for i in sm.i)
        xs = [p[0] for p in sm.v]
        ys = [p[1] for p in sm.v]
        zs = [p[2] for p in sm.v]
        a_pos = self.add_bytes(pos_b, len(sm.v), 5126, "VEC3", 34962, [min(xs), min(ys), min(zs)], [max(xs), max(ys), max(zs)])
        a_nor = self.add_bytes(nor_b, len(sm.n), 5126, "VEC3", 34962)
        us = [uv[0] for uv in sm.uv]
        vs = [uv[1] for uv in sm.uv]
        a_uv = self.add_bytes(uv_b, len(sm.uv), 5126, "VEC2", 34962,
                              [min(us), min(vs)], [max(us), max(vs)])
        a_col = self.add_bytes(col_b, len(sm.c), 5126, "VEC4", 34962)
        a_jnt = self.add_bytes(jnt_b, len(sm.j), 5121, "VEC4", 34962)
        a_wgt = self.add_bytes(wgt_b, len(sm.w), 5126, "VEC4", 34962)
        a_idx = self.add_bytes(idx_b, len(sm.i), 5123, "SCALAR", 34963)
        return {
            "name": sm.name,
            "primitives": [{
                "attributes": {
                    "POSITION": a_pos,
                    "NORMAL": a_nor,
                    "TEXCOORD_0": a_uv,
                    "COLOR_0": a_col,
                    "JOINTS_0": a_jnt,
                    "WEIGHTS_0": a_wgt,
                },
                "indices": a_idx,
                "material": sm.mat_idx,
            }],
        }

    def write(self, path, doc):
        self._pad()
        doc["buffers"] = [{"byteLength": len(self.bin)}]
        doc["bufferViews"] = self.bv
        doc["accessors"] = self.acc
        jb = json.dumps(doc, separators=(",", ":")).encode("utf-8")
        while len(jb) % 4:
            jb += b" "
        total = 12 + 8 + len(jb) + 8 + len(self.bin)
        with open(path, "wb") as f:
            f.write(struct.pack("<III", 0x46546C67, 2, total))
            f.write(struct.pack("<II", len(jb), 0x4E4F534A))
            f.write(jb)
            f.write(struct.pack("<II", len(self.bin), 0x004E4942))
            f.write(self.bin)


def write_png_rgb(path, w, h, rgb):
    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    rows = bytearray()
    for y in range(h):
        rows.append(0)
        rows.extend(rgb[y * w * 3:(y + 1) * w * 3])
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n")
        f.write(chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)))
        f.write(chunk(b"IDAT", zlib.compress(bytes(rows), 6)))
        f.write(chunk(b"IEND", b""))


def build_kit_textures(tex_dir):
    w, h = 512, 512
    # Base home texture uses pure blue primary (for applyCountyKit) & gold trim;
    # other kit textures (gk_home, gk_away, referee, umpire) have bespoke colors.
    specs = {
        "home": ((24, 68, 178), (242, 206, 48), (242, 244, 248)),
        "away": ((188, 28, 34), (245, 245, 248), (245, 245, 248)),
        "gk_home": ((28, 146, 72), (240, 212, 54), (26, 30, 38)),
        "gk_away": ((228, 118, 22), (248, 248, 250), (26, 30, 38)),
        "referee": ((32, 36, 44), (222, 226, 234), (24, 26, 32)),
        "umpire": ((238, 240, 244), (195, 200, 210), (32, 34, 40)),
    }
    for name, (prim, trim, shorts) in specs.items():
        rgb = bytearray(w * h * 3)
        for y in range(h):
            v = y / float(h - 1)
            for x in range(w):
                u = x / float(w - 1)
                weave = 2 if ((x * 17 + y * 11) % 4 < 2) else -2
                if v < 0.55:
                    # Jersey + collar + raglan trim stripes
                    is_trim = (v > 0.49 or v < 0.05 or abs(u - 0.10) < 0.018 or abs(u - 0.90) < 0.018)
                    col = trim if is_trim else prim
                elif v < 0.80:
                    # Shorts + side trim
                    is_trim = (abs(u - 0.25) < 0.02 or abs(u - 0.75) < 0.02)
                    col = trim if is_trim else shorts
                else:
                    # Socks + top hoop trim
                    is_trim = (v < 0.85 or (0.87 < v < 0.90))
                    col = trim if is_trim else prim
                # Fine lock-stitch ticks follow the collar, side-panel, and jersey hem seams.
                on_seam = (abs(v - 0.055) < 0.003 or abs(v - 0.49) < 0.003 or
                           abs(u - 0.10) < 0.003 or abs(u - 0.90) < 0.003)
                stitch = on_seam and ((x + 2 * y) // 4) % 2 == 0
                shade = 10 if stitch else weave
                o = (y * w + x) * 3
                rgb[o] = max(0, min(255, col[0] + shade))
                rgb[o + 1] = max(0, min(255, col[1] + shade))
                rgb[o + 2] = max(0, min(255, col[2] + shade))
        write_png_rgb(os.path.join(tex_dir, f"kit_{name}.png"), w, h, rgb)

    # Matching normal & roughness/AO maps for the 512x512 Hurling kit UV atlas
    norm_rgb = bytearray(w * h * 3)
    rough_rgb = bytearray(w * h * 3)
    for y in range(h):
        v = y / float(h - 1)
        for x in range(w):
            u = x / float(w - 1)
            seam = 0.0
            if abs(v - 0.055) < 0.004 or abs(v - 0.49) < 0.004 or abs(v - 0.55) < 0.008 or abs(v - 0.80) < 0.008 or abs(u - 0.10) < 0.006 or abs(u - 0.90) < 0.006:
                seam = 1.0
            # Low-amplitude crossed yarn relief, plus stronger raised seam stitches.
            fiber_u = 0.035 * math.sin(x * 2.2 + y * 0.16)
            fiber_v = 0.025 * math.sin(y * 2.2 - x * 0.16)
            nx = 0.09 * math.sin(x * 1.65 + y * 0.35) + fiber_u + (0.28 * math.sin((u - 0.5) * 40.0) if seam else 0.0)
            ny = 0.09 * math.cos(y * 1.65 - x * 0.35) + fiber_v + (0.28 * math.cos((v - 0.55) * 90.0) if seam else 0.0)
            nz = 1.0
            inv = 1.0 / math.sqrt(nx * nx + ny * ny + nz * nz)
            o = (y * w + x) * 3
            norm_rgb[o] = int((nx * inv * 0.5 + 0.5) * 255.0)
            norm_rgb[o + 1] = int((ny * inv * 0.5 + 0.5) * 255.0)
            norm_rgb[o + 2] = int((nz * inv * 0.5 + 0.5) * 255.0)

            rough = 0.78 if v < 0.55 else (0.70 if v < 0.80 else 0.84)
            if seam:
                rough = 0.55
            ao = 0.68 if seam else (0.90 if v < 0.55 else 0.86)
            cav = 0.60 if seam else 0.95
            rough_rgb[o] = int(rough * 255.0)
            rough_rgb[o + 1] = int(ao * 255.0)
            rough_rgb[o + 2] = int(cav * 255.0)
    write_png_rgb(os.path.join(tex_dir, "kit_normal.png"), w, h, norm_rgb)
    write_png_rgb(os.path.join(tex_dir, "kit_rough_ao.png"), w, h, rough_rgb)

    # Turf normal map
    ts = 512
    turf_rgb = bytearray(ts * ts * 3)
    for y in range(ts):
        uy = y / float(ts)
        for x in range(ts):
            ux = x / float(ts)
            a1 = 2.0 * math.pi * (ux * 29.0 + 0.15 * math.sin(2.0 * math.pi * uy * 7.0))
            a2 = 2.0 * math.pi * (uy * 31.0 + 0.15 * math.cos(2.0 * math.pi * ux * 9.0))
            a3 = 2.0 * math.pi * (ux * 67.0 - uy * 53.0)
            nx = 0.22 * math.sin(a1) + 0.10 * math.cos(a3)
            ny = 0.22 * math.cos(a2) + 0.10 * math.sin(a3)
            nz = 1.0
            inv = 1.0 / math.sqrt(nx * nx + ny * ny + nz * nz)
            o = (y * ts + x) * 3
            turf_rgb[o] = int((nx * inv * 0.5 + 0.5) * 255.0)
            turf_rgb[o + 1] = int((ny * inv * 0.5 + 0.5) * 255.0)
            turf_rgb[o + 2] = int((nz * inv * 0.5 + 0.5) * 255.0)
    write_png_rgb(os.path.join(tex_dir, "turf_normal.png"), ts, ts, turf_rgb)


def main():
    repo = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    assets_dir = os.path.join(repo, "Hurling_3d", "assets")
    src_glb = os.path.join(assets_dir, "hurler_home.glb")
    out_glb = os.path.join(assets_dir, "hurler_squad.glb")
    out_parts = os.path.join(assets_dir, "hurler_squad.parts")
    tex_dir = os.path.join(assets_dir, "textures")

    with open(src_glb, "rb") as f:
        magic, ver, total = struct.unpack("<III", f.read(12))
        assert magic == 0x46546C67 and ver == 2
        jl, jtype = struct.unpack("<II", f.read(8))
        src_doc = json.loads(f.read(jl))
        bl, btype = struct.unpack("<II", f.read(8))
        src_bin = f.read(bl)

    writer = GlbWriter()

    # Copy inverseBindMatrices accessor + bufferView + all animation accessors/bufferViews
    old_to_new_acc = {}

    def copy_accessor(old_idx):
        if old_idx in old_to_new_acc:
            return old_to_new_acc[old_idx]
        a = src_doc["accessors"][old_idx]
        bv = src_doc["bufferViews"][a["bufferView"]]
        off = bv.get("byteOffset", 0)
        ln = bv["byteLength"]
        raw = src_bin[off:off + ln]
        new_idx = writer.add_bytes(
            raw, a["count"], a["componentType"], a["type"],
            bv.get("target"), a.get("min"), a.get("max"),
        )
        old_to_new_acc[old_idx] = new_idx
        return new_idx

    ibm_acc = copy_accessor(src_doc["skins"][0]["inverseBindMatrices"])
    new_anims = []
    for anim in src_doc["animations"]:
        samplers = []
        for s in anim["samplers"]:
            samplers.append({
                "input": copy_accessor(s["input"]),
                "output": copy_accessor(s["output"]),
                "interpolation": s.get("interpolation", "LINEAR"),
            })
        new_anims.append({
            "name": anim["name"],
            "samplers": samplers,
            "channels": anim["channels"],
        })

    # Build 12 squad/official looks x 7 role submeshes = 84 meshes, including
    # a dedicated per-look skin UV target that preserves procedural vertex-color fallback.
    meshes = []
    parts_lines = ["# mesh variant role  (Hurling 3D squad: 0-8 outfield, 9 GK, 10 referee, 11 umpire)"]
    mesh_nodes = []
    mesh_node_indices = []
    for v in range(12):
        for role, sm in build_variant(v):
            mi = len(meshes)
            meshes.append(writer.add_submesh(sm))
            parts_lines.append(f"{mi} {v} {role}")
            ni = 18 + mi
            mesh_nodes.append({"name": sm.name, "mesh": mi, "skin": 0})
            mesh_node_indices.append(ni)

    nodes = list(src_doc["nodes"][:18]) + mesh_nodes + [{"name": "Armature", "children": [0] + mesh_node_indices}]
    doc = {
        "asset": {"version": "2.0", "generator": "gen_hurler_squad.py"},
        "scene": 0,
        "scenes": [{"nodes": [len(nodes) - 1]}],
        "nodes": nodes,
        "materials": [
            {"name": "body", "pbrMetallicRoughness": {"baseColorFactor": [1, 1, 1, 1], "metallicFactor": 0, "roughnessFactor": 0.72}},
            {"name": "kit", "pbrMetallicRoughness": {"baseColorFactor": [1, 1, 1, 1], "metallicFactor": 0, "roughnessFactor": 0.80}},
            {"name": "skin", "extras": {"role": "skin", "uv_layout": "hurling-skin-4x3-v1", "scan_target_only": True},
             "pbrMetallicRoughness": {"baseColorFactor": [1, 1, 1, 1], "metallicFactor": 0, "roughnessFactor": 0.72}},
        ],
        "meshes": meshes,
        "skins": [{"name": "HurlerSquadSkin", "joints": list(range(18)), "inverseBindMatrices": ibm_acc, "skeleton": 0}],
        "animations": new_anims,
    }
    writer.write(out_glb, doc)
    with open(out_parts, "w") as f:
        f.write("\n".join(parts_lines) + "\n")
    build_kit_textures(tex_dir)
    print(f"Wrote {out_glb} ({len(meshes)} meshes, 12 looks, {len(new_anims)} clips) + {out_parts} + textures in {tex_dir}")


if __name__ == "__main__":
    main()
