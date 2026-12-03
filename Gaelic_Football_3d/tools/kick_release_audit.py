#!/usr/bin/env python3
"""Release-alignment audit for the Meshy kick actions (#646).

The simulation releases the ball at a canonical time for each action
(``game_apply_canonical_action_timing``). The animation therefore has to have
the kicking foot near the ball at that moment. This tool plays each shipped
window at its canonical release and reports where the feet actually are, so a
take that releases the ball from mid-follow-through is measurable instead of
argued about.

Report only: it never writes a shipped animation and never promotes a clip.
"""

from __future__ import annotations

import argparse
import json
import re
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from kick_lean_audit import _mat_mul, _mat_q, _mat_t, _tilt_sag  # noqa: E402

# Canonical simulation release per action, from game_apply_canonical_action_timing().
CANONICAL_RELEASE = {
    "GAME_ACT_KICK": 0.360,
    "GAME_ACT_FREE_KICK": 0.500,
    "GAME_ACT_KICKOUT": 0.620,
    "GAME_ACT_GROUND_KICK": 0.500,
}

# Foot above this at release, in metres, means the ball left while the leg was
# still rising rather than at the strike.
GROUND_TOLERANCE_M = 0.35


def read_header(path: Path):
    """Pull the shipped windows out of the generated meshy_clips.h."""
    text = path.read_text()
    pattern = re.compile(
        r'\{\s*(GAME_ACT_\w+),\s*"([^"]+)",\s*([\d.]+)f,\s*([\d.]+)f,\s*([\d.]+)f,\s*(\d)\s*\}'
    )
    rows = []
    for m in pattern.finditer(text):
        rows.append(
            {
                "action": m.group(1),
                "clip": m.group(2),
                "start": float(m.group(3)),
                "end": float(m.group(4)),
                "rate": float(m.group(5)),
                "contact_by": int(m.group(6)),
            }
        )
    return rows


def _load_glb(glb_path: Path):
    raw = glb_path.read_bytes()
    clen = struct.unpack_from("<I", raw, 12)[0]
    gltf = json.loads(raw[20 : 20 + clen].decode())
    blen = struct.unpack_from("<I", raw, 20 + clen)[0]
    bin_data = raw[28 + clen : 28 + clen + blen]

    def read_acc(idx):
        acc = gltf["accessors"][idx]
        bv = gltf["bufferViews"][acc["bufferView"]]
        off = bv.get("byteOffset", 0) + acc.get("byteOffset", 0)
        k = {"SCALAR": 1, "VEC3": 3, "VEC4": 4}[acc["type"]]
        return [
            struct.unpack_from(f"<{k}f", bin_data, off + i * k * 4)
            for i in range(acc["count"])
        ]

    return gltf, read_acc


def pose_at(gltf, read_acc, clip_name: str, times):
    """World positions of pelvis, both feet and the neck at each time."""
    nodes = gltf["nodes"]
    parents = [-1] * len(nodes)
    for pi, nd in enumerate(nodes):
        for ch in nd.get("children", []):
            parents[ch] = pi
    nmap = {nd.get("name", ""): idx for idx, nd in enumerate(nodes)}
    anim = next(a for a in gltf["animations"] if a.get("name") == clip_name)
    chans = {}
    for ch in anim["channels"]:
        samp = anim["samplers"][ch["sampler"]]
        ts = [x[0] for x in read_acc(samp["input"])]
        vs = read_acc(samp["output"])
        chans.setdefault(ch["target"]["node"], {})[ch["target"]["path"]] = (ts, vs)

    def locals_for(ni, t):
        tr = list(nodes[ni].get("translation", [0, 0, 0]))
        ro = list(nodes[ni].get("rotation", [0, 0, 0, 1]))
        for path, (ts, vs) in chans.get(ni, {}).items():
            j = 0
            while j + 1 < len(ts) and ts[j + 1] <= t:
                j += 1
            if path == "translation":
                tr = list(vs[j])
            elif path == "rotation":
                ro = list(vs[j])
        return tr, ro

    out = []
    for t in times:
        world = {}

        def get_w(ni):
            if ni in world:
                return world[ni]
            tr, ro = locals_for(ni, t)
            M = _mat_mul(_mat_t(*tr), _mat_q(ro))
            W = M if parents[ni] < 0 else _mat_mul(get_w(parents[ni]), M)
            world[ni] = W
            return W

        names = ("pelvis", "foot_l", "foot_r", "neck_01")
        pos = {n: [get_w(nmap[n])[r][3] for r in range(3)] for n in names if n in nmap}
        out.append({"t": t, **pos})
    return out


def _tilt(pos):
    p, n = pos["pelvis"], pos["neck_01"]
    tilt, _ = _tilt_sag(n[0] - p[0], n[1] - p[1], n[2] - p[2])
    return round(tilt, 2)


def run_audit(repo_root: Path):
    root = Path(repo_root)
    header = read_header(root / "Gaelic_Football_3d/src/meshy_clips.h")
    gltf, read_acc = _load_glb(root / "Gaelic_Football_3d/assets/models/gaelic_player.glb")
    rows = []
    for row in header:
        if row["contact_by"] != 1 or row["action"] not in CANONICAL_RELEASE:
            continue
        release = CANONICAL_RELEASE[row["action"]]
        release_clip_t = round(row["start"] + release * row["rate"], 3)
        # Sample the window to find which leg is the kicking one (it goes highest).
        step = max(0.02, (row["end"] - row["start"]) / 24.0)
        sweep = []
        t = row["start"]
        while t <= row["end"] + 1e-6:
            sweep.append(t)
            t += step
        poses = pose_at(gltf, read_acc, row["clip"], [release_clip_t] + sweep)
        at_release, window = poses[0], poses[1:]
        kick_leg = max(("foot_l", "foot_r"), key=lambda k: max(p[k][1] for p in window))
        support_leg = "foot_r" if kick_leg == "foot_l" else "foot_l"
        peak = max(p[kick_leg][1] for p in window)
        rows.append(
            {
                "action": row["action"],
                "clip": row["clip"],
                "window": [row["start"], row["end"], row["rate"]],
                "release_sim_s": release,
                "release_clip_s": release_clip_t,
                "kick_leg": kick_leg,
                "kick_foot_m_at_release": round(at_release[kick_leg][1], 3),
                "support_foot_m_at_release": round(at_release[support_leg][1], 3),
                "kick_foot_peak_m": round(peak, 3),
                "tilt_deg_at_release": _tilt(at_release),
                "on_ground_at_release": at_release[kick_leg][1] <= GROUND_TOLERANCE_M,
            }
        )
    return {"ground_tolerance_m": GROUND_TOLERANCE_M, "actions": rows}


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--repo-root", default=Path(__file__).resolve().parents[2])
    a = ap.parse_args(argv)
    rep = run_audit(Path(a.repo_root))
    print("action                 clip                   release  kick-foot  support  peak   tilt  ok")
    for r in rep["actions"]:
        print(
            "%-22s %-22s %6.3fs %8.3fm %7.3fm %6.3fm %5.1f  %s"
            % (
                r["action"],
                r["clip"],
                r["release_clip_s"],
                r["kick_foot_m_at_release"],
                r["support_foot_m_at_release"],
                r["kick_foot_peak_m"],
                r["tilt_deg_at_release"],
                "yes" if r["on_ground_at_release"] else "NO",
            )
        )
    return 0


if __name__ == "__main__":
    sys.exit(main())
