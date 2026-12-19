#!/usr/bin/env python3
"""Three-stage torso lean audit for Gaelic kick-pass animations (#646).

Compares raw Meshy BVH -> normalized Sprite Forge JSON -> shipped GLB
across setup, plant, contact, peak back-tilt, and recovery without
modifying any shipped animation or promoting any candidate clip.
"""

from __future__ import annotations

import argparse
import json
import math
import struct
from pathlib import Path


def _mat_mul(A, B):
    return [[sum(A[i][k] * B[k][j] for k in range(4)) for j in range(4)] for i in range(4)]


def _mat_t(x, y, z):
    return [[1, 0, 0, x], [0, 1, 0, y], [0, 0, 1, z], [0, 0, 0, 1]]


def _mat_q(q):
    x, y, z, w = q
    return [
        [1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w), 0],
        [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w), 0],
        [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y), 0],
        [0, 0, 0, 1],
    ]


def _rot_axis(ax, deg):
    r = math.radians(deg)
    c, s = math.cos(r), math.sin(r)
    if ax == "X":
        return [[1, 0, 0, 0], [0, c, -s, 0], [0, s, c, 0], [0, 0, 0, 1]]
    if ax == "Y":
        return [[c, 0, s, 0], [0, 1, 0, 0], [-s, 0, c, 0], [0, 0, 0, 1]]
    return [[c, -s, 0, 0], [s, c, 0, 0], [0, 0, 1, 0], [0, 0, 0, 1]]


def _mm3(A, B):
    return [[sum(A[i][k] * B[k][j] for k in range(3)) for j in range(3)] for i in range(3)]


def _mv3(A, v):
    return [sum(A[i][j] * v[j] for j in range(3)) for i in range(3)]


def _euler3(x, y, z):
    def rx(d):
        r = math.radians(d)
        c, s = math.cos(r), math.sin(r)
        return [[1, 0, 0], [0, c, -s], [0, s, c]]

    def ry(d):
        r = math.radians(d)
        c, s = math.cos(r), math.sin(r)
        return [[c, 0, s], [0, 1, 0], [-s, 0, c]]

    def rz(d):
        r = math.radians(d)
        c, s = math.cos(r), math.sin(r)
        return [[c, -s, 0], [s, c, 0], [0, 0, 1]]

    return _mm3(rx(x), _mm3(ry(y), rz(z)))


def _tilt_sag(dx, dy, dz):
    length = math.sqrt(dx * dx + dy * dy + dz * dz)
    tilt = math.degrees(math.acos(max(-1.0, min(1.0, dy / length))))
    sag = math.degrees(math.atan2(dz, dy))
    return tilt, sag


def parse_bvh(path: Path):
    lines = path.read_text(encoding="utf-8").splitlines()
    stack, joints, channels = [], [], []
    i = 0
    while i < len(lines):
        tok = lines[i].strip().split()
        if not tok:
            i += 1
            continue
        if tok[0] in ("ROOT", "JOINT"):
            j = {"name": tok[1], "parent": stack[-1] if stack else -1, "offset": [0.0, 0.0, 0.0], "ch": []}
            idx = len(joints)
            joints.append(j)
            stack.append(idx)
        elif tok[0] == "End":
            j = {"name": joints[stack[-1]]["name"] + "_end", "parent": stack[-1], "offset": [0.0, 0.0, 0.0], "ch": []}
            idx = len(joints)
            joints.append(j)
            stack.append(idx)
        elif tok[0] == "OFFSET":
            joints[stack[-1]]["offset"] = [float(x) for x in tok[1:4]]
        elif tok[0] == "CHANNELS":
            n = int(tok[1])
            for c in tok[2 : 2 + n]:
                joints[stack[-1]]["ch"].append(len(channels))
                channels.append((stack[-1], c))
        elif tok[0] == "}":
            stack.pop()
        elif tok[0] == "MOTION":
            nframes = int(lines[i + 1].split()[1])
            ft = float(lines[i + 2].split()[2])
            frames = [[float(x) for x in line.split()] for line in lines[i + 3 : i + 3 + nframes]]
            return joints, channels, ft, frames
        i += 1
    raise ValueError(f"Missing MOTION block in {path}")


def eval_bvh(path: Path, times):
    joints, channels, ft, frames = parse_bvh(path)
    jmap = {j["name"]: idx for idx, j in enumerate(joints)}
    hips_i = jmap["Hips"]
    neck_i = jmap.get("Neck1", jmap.get("Neck", jmap["Head"]))
    chest_i = jmap.get("Chest")
    out = []
    for t in times:
        fi = min(len(frames) - 1, max(0, round(t / ft)))
        vals = frames[fi]
        world = [None] * len(joints)
        chest_x = 0.0
        for ji, j in enumerate(joints):
            tx, ty, tz = j["offset"]
            T = [[1, 0, 0, 0], [0, 1, 0, 0], [0, 0, 1, 0], [0, 0, 0, 1]]
            R = [[1, 0, 0, 0], [0, 1, 0, 0], [0, 0, 1, 0], [0, 0, 0, 1]]
            for ci in j["ch"]:
                _, cname = channels[ci]
                v = vals[ci]
                if cname == "Xposition":
                    T = _mat_mul(T, _mat_t(v, 0, 0))
                elif cname == "Yposition":
                    T = _mat_mul(T, _mat_t(0, v, 0))
                elif cname == "Zposition":
                    T = _mat_mul(T, _mat_t(0, 0, v))
                elif cname == "Xrotation":
                    R = _mat_mul(R, _rot_axis("X", v))
                    if ji == chest_i:
                        chest_x = v
                elif cname == "Yrotation":
                    R = _mat_mul(R, _rot_axis("Y", v))
                elif cname == "Zrotation":
                    R = _mat_mul(R, _rot_axis("Z", v))
            loc = _mat_mul(_mat_t(tx, ty, tz), _mat_mul(T, R)) if j["parent"] < 0 else _mat_mul(_mat_t(tx, ty, tz), R)
            world[ji] = loc if j["parent"] < 0 else _mat_mul(world[j["parent"]], loc)
        hp = [world[hips_i][r][3] for r in range(3)]
        np_ = [world[neck_i][r][3] for r in range(3)]
        tilt, sag = _tilt_sag(np_[0] - hp[0], np_[1] - hp[1], np_[2] - hp[2])
        out.append({"t": t, "tilt_deg": round(tilt, 2), "sag_deg": round(sag, 2), "chest_xrot_deg": round(chest_x, 2)})
    return out


def eval_json(path: Path, times):
    d = json.loads(path.read_text(encoding="utf-8"))
    dur = d["duration"]
    out = []
    for t in times:
        u = t / dur
        k = min(d["keys"], key=lambda x: abs(x[0] - u))
        p = k[1]
        hp = p.get("hips", [0, 0, 0])
        sp = p.get("spine", [0, 0, 0])
        ch = p.get("chest", [0, 0, 0])
        R_h = _euler3(*hp)
        R_s = _mm3(R_h, _euler3(sp[0], sp[1], -sp[2]))
        R_c = _mm3(R_s, _euler3(ch[0], ch[1], -ch[2]))
        p_s = _mv3(R_h, [0, 0.10, 0])
        p_c = [p_s[i] + _mv3(R_s, [0, 0.20, 0])[i] for i in range(3)]
        p_n = [p_c[i] + _mv3(R_c, [0, 0.21, 0])[i] for i in range(3)]
        tilt, sag = _tilt_sag(p_n[0], p_n[1], p_n[2])
        out.append({"t": t, "tilt_deg": round(tilt, 2), "sag_deg": round(sag, 2)})
    return out


def eval_glb(glb_path: Path, clip_name: str, times):
    raw = glb_path.read_bytes()
    clen = struct.unpack_from("<I", raw, 12)[0]
    gltf = json.loads(raw[20 : 20 + clen].decode())
    blen = struct.unpack_from("<I", raw, 20 + clen)[0]
    bin_data = raw[28 + clen : 28 + clen + blen]

    def read_acc(idx):
        acc = gltf["accessors"][idx]
        bv = gltf["bufferViews"][acc["bufferView"]]
        off = bv.get("byteOffset", 0) + acc.get("byteOffset", 0)
        n = acc["count"]
        k = {"SCALAR": 1, "VEC3": 3, "VEC4": 4}[acc["type"]]
        return [struct.unpack_from(f"<{k}f", bin_data, off + i * k * 4) for i in range(n)]

    nodes = gltf["nodes"]
    parents = [-1] * len(nodes)
    for pi, nd in enumerate(nodes):
        for ch in nd.get("children", []):
            parents[ch] = pi
    nmap = {nd.get("name", ""): idx for idx, nd in enumerate(nodes)}
    pelvis_i = nmap["pelvis"]
    neck_i = nmap["neck_01"]
    anim = next(a for a in gltf["animations"] if a.get("name") == clip_name)
    chans = {}
    for ch in anim["channels"]:
        samp = anim["samplers"][ch["sampler"]]
        ts = [x[0] for x in read_acc(samp["input"])]
        vs = read_acc(samp["output"])
        chans.setdefault(ch["target"]["node"], {})[ch["target"]["path"]] = (ts, vs)

    out = []
    for t in times:
        world = {}

        def get_w(ni):
            if ni in world:
                return world[ni]
            nd = nodes[ni]
            tr = list(nd.get("translation", [0, 0, 0]))
            ro = list(nd.get("rotation", [0, 0, 0, 1]))
            if ni in chans:
                for path, (ts, vs) in chans[ni].items():
                    j = 0
                    while j + 1 < len(ts) and ts[j + 1] <= t:
                        j += 1
                    v = vs[j]
                    if path == "translation":
                        tr = list(v)
                    elif path == "rotation":
                        ro = list(v)
            M = _mat_mul(_mat_t(*tr), _mat_q(ro))
            W = M if parents[ni] < 0 else _mat_mul(get_w(parents[ni]), M)
            world[ni] = W
            return W

        hp = [get_w(pelvis_i)[r][3] for r in range(3)]
        np_ = [get_w(neck_i)[r][3] for r in range(3)]
        tilt, sag = _tilt_sag(np_[0] - hp[0], np_[1] - hp[1], np_[2] - hp[2])
        out.append({"t": t, "tilt_deg": round(tilt, 2), "sag_deg": round(sag, 2)})
    return out


def run_audit(repo_root: Path):
    times = [0.0, 0.80, 1.067, 1.20, 1.45, 1.65, 1.90, 2.20]
    glb = repo_root / "Gaelic_Football_3d/assets/models/gaelic_player.glb"
    clips = {}
    for key, bvh_rel, json_rel, glb_name in (
        (
            "high_kick_pass",
            "sprite_forge/motion_library_owned/src/meshy/gaelic/high_kick_pass.bvh",
            "sprite_forge/motion_library_owned/mz_gaelic_high_kick_pass.json",
            "mz_high_kick_pass",
        ),
        (
            "low_kick_pass",
            "sprite_forge/motion_library_owned/src/meshy/gaelic/low_kick_pass.bvh",
            "sprite_forge/motion_library_owned/mz_gaelic_low_kick_pass.json",
            "mz_low_kick_pass",
        ),
    ):
        b = eval_bvh(repo_root / bvh_rel, times)
        j = eval_json(repo_root / json_rel, times)
        g = eval_glb(glb, glb_name, times)
        rows = []
        for rb, rj, rg in zip(b, j, g):
            rows.append(
                {
                    "t": rb["t"],
                    "bvh_tilt_deg": rb["tilt_deg"],
                    "bvh_sag_deg": rb["sag_deg"],
                    "bvh_chest_xrot_deg": rb["chest_xrot_deg"],
                    "json_tilt_deg": rj["tilt_deg"],
                    "json_sag_deg": rj["sag_deg"],
                    "glb_tilt_deg": rg["tilt_deg"],
                    "glb_sag_deg": rg["sag_deg"],
                    "stage1_to_2_delta_deg": round(rj["tilt_deg"] - rb["tilt_deg"], 2),
                    "stage2_to_3_delta_deg": round(rg["tilt_deg"] - rj["tilt_deg"], 2),
                }
            )
        clips[key] = rows
    clips["legacy_kick_run"] = eval_glb(glb, "kick_run", [0.0, 0.2, 0.4, 0.6, 0.8, 1.0])
    return {
        "root_cause": (
            "Meshy BVH maps Chest -> upperchest in bonemap.py, which the mannequin "
            "skeleton lacks in retarget/pose_from_world; dropping Chest forward "
            "compensation shifts Stage 1->2 backward by ~7-12 deg while Stage 2->3 "
            "stays within ~0-3 deg."
        ),
        "clips": clips,
    }


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--json", action="store_true")
    args = ap.parse_args()
    root = Path(__file__).resolve().parents[2]
    report = run_audit(root)
    if args.json:
        print(json.dumps(report, indent=2))
        return
    print("Root cause:", report["root_cause"])
    for name in ("high_kick_pass", "low_kick_pass"):
        print(f"=== {name} ===")
        for r in report["clips"][name]:
            print(
                f"  t={r['t']:5.3f}s | BVH {r['bvh_tilt_deg']:5.1f} (sag {r['bvh_sag_deg']:+5.1f}, "
                f"ChestX {r['bvh_chest_xrot_deg']:+5.1f}) -> JSON {r['json_tilt_deg']:5.1f} "
                f"(sag {r['json_sag_deg']:+5.1f}) -> GLB {r['glb_tilt_deg']:5.1f} "
                f"(sag {r['glb_sag_deg']:+5.1f}) | d12={r['stage1_to_2_delta_deg']:+5.1f} "
                f"d23={r['stage2_to_3_delta_deg']:+5.1f}"
            )


if __name__ == "__main__":
    main()
