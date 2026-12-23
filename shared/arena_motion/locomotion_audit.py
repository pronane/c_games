#!/usr/bin/env python3
"""Locomotion coverage audit (#1045): measure authored stride speeds from the
shipped GLBs and model the C runtimes' speed coverage / planted-foot slip.

Why this exists: sidecar ``stride_m``/``cadence_spm`` metadata is inconsistent
between rigs (e.g. Hurling jog claims 300 spm for a 0.83 s cycle, and the
sprint clips carry no stride at all), so authored speeds cannot be trusted
from metadata. This tool instead FK-samples foot/root trajectories and:

1. Measures per-foot forward-axis range (plant-to-toe-off travel relative to
   the root) = step length; authored speed = steps/loop x step / duration.
2. Counts steps per loop from cyclic foot-height contacts.
3. Reports maximum hip-relative foot excursion angle (the "split" measure:
   authored run already reaches ~42 deg before any runtime stretching).
4. Replicates the C games' desiredClip/locomotionRate/strideLimit/strideScale
   formulas (Gaelic/Hurling main.c, post-#1045-fix: authored-speed cadence cap,
   45 deg excursion cap) including stretchLeg's reach clamp. Pre-fix baseline
   tables are recorded in docs/LOCOMOTION_AUDIT_1045.md.

Model notes (documented approximations, see docs/LOCOMOTION_AUDIT_1045.md):
- Clips are baked in-place (root XZ ~stationary), so root-relative foot
  travel is the distance the controller advances per step in authored terms.
- stretchLeg scales the model-forward foot offset and clamps hip->foot
  distance to 0.97 * leg length (L1+L2 from the bind pose). The effective
  scale cap is computed at the max-excursion sample.
- The runtime model ignores accel/turning prefer modifiers (straight-line
  steady speed only) and the jog ramp is included for the jog clip.

Usage: python3 shared/arena_motion/locomotion_audit.py [--json out.json]
Report tool: exit 0. Tests assert on the JSON output.
"""

from __future__ import annotations

import argparse
import json
import math
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


# ---------------------------------------------------------------- GLB / FK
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


def _mat_s(s):
    return [[s[0], 0, 0, 0], [0, s[1], 0, 0], [0, 0, s[2], 0], [0, 0, 0, 1]]


class Glb:
    def __init__(self, path: Path):
        raw = path.read_bytes()
        clen = struct.unpack_from("<I", raw, 12)[0]
        self.doc = json.loads(raw[20 : 20 + clen].decode())
        blen = struct.unpack_from("<I", raw, 20 + clen)[0]
        self.bin = raw[28 + clen : 28 + clen + blen]
        self.nodes = self.doc["nodes"]
        self.parents = [-1] * len(self.nodes)
        for pi, nd in enumerate(self.nodes):
            for ch in nd.get("children", []):
                self.parents[ch] = pi
        self.nmap = {nd.get("name", ""): i for i, nd in enumerate(self.nodes)}
        self.anims = {}
        for a in self.doc.get("animations", []):
            chans = {}
            for ch in a["channels"]:
                samp = a["samplers"][ch["sampler"]]
                ts = [x[0] for x in self._acc(samp["input"])]
                vs = self._acc(samp["output"])
                chans.setdefault(ch["target"]["node"], {})[ch["target"]["path"]] = (ts, vs)
            dur = max((max(ts) for ts, _ in (c[k] for c in chans.values() for k in c)), default=0.0)
            self.anims[a.get("name", "")] = (chans, dur)

    def _acc(self, idx):
        acc = self.doc["accessors"][idx]
        bv = self.doc["bufferViews"][acc["bufferView"]]
        off = bv.get("byteOffset", 0) + acc.get("byteOffset", 0)
        n = acc["count"]
        k = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}[acc["type"]]
        fmt = {5126: "f", 5123: "H", 5121: "B", 5125: "I"}[acc["componentType"]]
        size = struct.calcsize(fmt)
        return [struct.unpack_from(f"<{k}{fmt}", self.bin, off + i * k * size) for i in range(n)]

    def node_index(self, name):
        if name in self.nmap:
            return self.nmap[name]
        low = name.lower()
        for n, i in self.nmap.items():
            if n.lower() == low:
                return i
        raise KeyError(f"node {name!r} not found")

    def _world(self, chans, ni, t, cache):
        if ni in cache:
            return cache[ni]
        nd = self.nodes[ni]
        tr = list(nd.get("translation", [0, 0, 0]))
        ro = list(nd.get("rotation", [0, 0, 0, 1]))
        sc = list(nd.get("scale", [1, 1, 1]))
        if chans and ni in chans:
            for path, (ts, vs) in chans[ni].items():
                j = 0
                while j + 1 < len(ts) and ts[j + 1] <= t:
                    j += 1
                v = vs[j]
                if path == "translation":
                    tr = list(v)
                elif path == "rotation":
                    ro = list(v)
                elif path == "scale":
                    sc = list(v)
        M = _mat_mul(_mat_mul(_mat_t(*tr), _mat_q(ro)), _mat_s(sc))
        W = M if self.parents[ni] < 0 else _mat_mul(self._world(chans, self.parents[ni], t, cache), M)
        cache[ni] = W
        return W

    def sample(self, clip, names, hz=60):
        """World positions per named node at hz over the clip (None = bind pose)."""
        names = list(names)
        idx = {n: self.node_index(n) for n in names}
        out = {n: [] for n in names}
        if clip is None:
            cache: dict = {}
            for n, ni in idx.items():
                W = self._world(None, ni, 0.0, cache)
                out[n] = [[W[0][3], W[1][3], W[2][3]]]
            return 0.0, out
        chans, dur = self.anims[clip]
        steps = max(2, int(round(dur * hz)))
        for s in range(steps + 1):
            t = min(dur, s / hz)
            cache = {}
            for n, ni in idx.items():
                W = self._world(chans, ni, t, cache)
                out[n].append([W[0][3], W[1][3], W[2][3]])
        return dur, out

    def leg_length(self, thigh, calf, foot):
        _, pos = self.sample(None, [thigh, calf, foot])
        return math.dist(pos[thigh][0], pos[calf][0]) + math.dist(pos[calf][0], pos[foot][0])


# ------------------------------------------------------------- measurement
def _percentile(xs, q):
    xs = sorted(xs)
    if not xs:
        return 0.0
    i = min(len(xs) - 1, max(0, int(round(q * (len(xs) - 1)))))
    return xs[i]


def measure_clip(glb: Glb, clip: str, root: str, foot_l: str, foot_r: str, leg_len: float) -> dict:
    dur, pos = glb.sample(clip, [root, foot_l, foot_r])
    roots, fl, fr = pos[root], pos[foot_l], pos[foot_r]
    n = len(roots)
    hip_h = sum(r[1] for r in roots) / n

    # Root-relative foot XZ offsets; forward axis = principal axis of pooled XZ.
    offs = {foot_l: [], foot_r: []}
    for foot, key in ((fl, foot_l), (fr, foot_r)):
        for i in range(n):
            offs[key].append((foot[i][0] - roots[i][0], foot[i][2] - roots[i][2]))
    pooled = offs[foot_l] + offs[foot_r]
    mx = sum(p[0] for p in pooled) / len(pooled)
    mz = sum(p[1] for p in pooled) / len(pooled)
    sxx = sum((p[0] - mx) ** 2 for p in pooled)
    szz = sum((p[1] - mz) ** 2 for p in pooled)
    sxz = sum((p[0] - mx) * (p[1] - mz) for p in pooled)
    theta = 0.5 * math.atan2(2 * sxz, sxx - szz) if (sxx != szz or sxz != 0) else 0.0
    ax, az = math.cos(theta), math.sin(theta)

    def fwd(key):
        return [p[0] * ax + p[1] * az for p in offs[key]]

    # Step length per foot: robust forward range (5-95 percentile) over the loop.
    ranges = {}
    for key in (foot_l, foot_r):
        v = fwd(key)
        ranges[key] = _percentile(v, 0.95) - _percentile(v, 0.05)
    step_len = sum(ranges.values()) / 2.0

    # Steps per loop: cyclic height contacts (duplicate the loop once).
    def count_contacts(foot):
        ys = [p[1] for p in foot] * 2
        thresh = min(ys) + 0.08
        starts = 0
        for i in range(n):
            if ys[i] <= thresh and ys[i - 1] > thresh:
                starts += 1
        return starts

    steps = count_contacts(fl) + count_contacts(fr)
    cycle = step_len * steps
    authored = cycle / dur if dur > 0 else 0.0

    # Excursion + components at the max-excursion sample (for reach/split caps).
    max_exc = 0.0
    comp = (0.0, 0.0, 0.0)
    for foot in (fl, fr):
        for i in range(n):
            d = (foot[i][0] - roots[i][0], foot[i][1] - roots[i][1], foot[i][2] - roots[i][2])
            exc = math.hypot(d[0], d[2])
            if exc > max_exc:
                max_exc = exc
                comp = d
    # Effective scale caps.
    reach = leg_len * 0.97
    dx, dy, dz = comp
    fwd_abs = abs(dx * ax + dz * az)
    lat_abs = abs(-dx * az + dz * ax)
    s_reach = inf = float("inf")
    # stretchLeg scales model-forward offset; model forward ~= PCA axis here.
    rem = reach * reach - dy * dy - lat_abs * lat_abs
    if fwd_abs > 1e-6 and rem > 0:
        s_reach = math.sqrt(rem) / fwd_abs
    s_split = (hip_h * math.tan(math.radians(45.0)) / max_exc) if max_exc > 0 else inf

    return {
        "clip": clip,
        "duration_s": round(dur, 4),
        "steps_per_loop": steps,
        "step_length_m": round(step_len, 4),
        "cycle_distance_m": round(cycle, 4),
        "authored_speed_mps": round(authored, 4),
        "max_foot_excursion_m": round(max_exc, 4),
        "max_excursion_deg": round(math.degrees(math.atan2(max_exc, hip_h)), 1) if hip_h > 0 else 0.0,
        "hip_height_m": round(hip_h, 4),
        "leg_length_m": round(leg_len, 4),
        "scale_cap_reach": round(s_reach, 3) if s_reach != inf else None,
        "scale_cap_split45": round(s_split, 3),
    }


# ------------------------------------------- C runtime coverage model (#1045)
def _clamp(x, lo, hi):
    return max(lo, min(hi, x))


def c_coverage(speed, role, m, stride_scale_max, honest=False, floor=0.45):
    """Mirror desiredClip/locomotionRate/strideLimit/stretchLeg (straight-line)."""
    clip_len = m["duration_s"]
    authored_cycle = m["cycle_distance_m"]
    is_jog = role == "jog"
    prefer = _clamp(1.05 + 0.16 * speed, 1.05, 2.15) if is_jog else _clamp(0.90 + 0.13 * speed, 0.90, 2.15)
    # #1045 fix: cadence cap at authored ground speed (no backward skating).
    if authored_cycle > 0 and speed > 0.05:
        prefer = min(prefer, max(speed / authored_cycle, floor))
    rate = _clamp(prefer * clip_len, 0.30, 1.70)
    cycles = rate / clip_len if clip_len > 0 else 0.0
    stride_limit = 1.0 + (stride_scale_max - 1.0) * _clamp((speed - 1.0) / 6.0, 0.0, 1.0)
    stride = min(speed / prefer if prefer > 0 else 0.0, 2.25)
    scale = _clamp(stride / authored_cycle, 1.0, stride_limit) if authored_cycle > 0 else 1.0
    if is_jog:
        x = _clamp((speed - 2.2) / 1.0, 0.0, 1.0)
        amount = x * x * (3 - 2 * x)
        scale = 1.0 + (scale - 1.0) * amount
    if m.get("scale_cap_reach") is not None:
        scale = min(scale, m["scale_cap_reach"])
    if honest:
        scale = min(scale, m["scale_cap_split45"])
    covered = cycles * authored_cycle * scale
    return {
        "speed_mps": speed, "clip": role, "cycles_per_s": round(cycles, 3),
        "stride_scale": round(scale, 3), "covered_mps": round(covered, 3),
        "slip_mps": round(speed - covered, 3),
    }


def c_select(speed, carrying, game):
    if carrying:
        return "run_ball"
    if game == "hurling":
        return "jog" if speed < 4.6 else "run"
    return "jog" if speed < 4.0 else "run"


# ------------------------------------------------------------------- audit
GAMES = [
    # game, glb, root, footL, footR, thigh, calf (leg chain), clips{role: name}, scaleMax
    ("gaelic", "Gaelic_Football_3d/assets/models/gaelic_player.glb", "pelvis", "foot_l", "foot_r",
     "thigh_l", "calf_l",
     {"jog": "jog", "run": "run", "run_ball": "run_ball", "sprint": "mz_sprint", "carry": "mz_carry", "sidestep": "sidestep"}, 1.75),
    ("hurling", "Hurling_3d/assets/hurler_squad.glb", "hips", "L_foot", "R_foot",
     "L_thigh", "L_shin",
     {"jog": "jog", "run": "sprint", "carry": "solo_run", "run_ball": "solo_run"}, 1.75),
    ("aussie", "aussies_rules_3d/public/assets/afl_player.glb", "pelvis", "foot_l", "foot_r",
     "thigh_l", "calf_l",
     {"jog": "jog", "run": "run"}, 1.75),
]


# Clips fitted from a captured run: ground covered per loop, measured on the take itself.  Foot range x steps misses the
# flight phase, which is half of a fast stride.  Same numbers as CMU_RUNS in Hurling_3d/tools/hurling_clips.py.
CAPTURED_GROUND = {("hurling", "jog"): 2.70, ("hurling", "sprint"): 3.54, ("hurling", "solo_run"): 3.54}


def run_audit() -> dict:
    report = {"games": {}}
    for game, glb_rel, root, fl_name, fr_name, thigh, calf, clips, scale_max in GAMES:
        glb_path = ROOT / glb_rel
        entry = {"glb": glb_rel, "clips": {}, "coverage": [], "coverage_honest": []}
        if not glb_path.exists():
            entry["error"] = "glb missing"
            report["games"][game] = entry
            continue
        glb = Glb(glb_path)
        try:
            leg_len = glb.leg_length(thigh, calf, fl_name)
        except Exception:
            leg_len = 0.95
        entry["leg_length_m"] = round(leg_len, 4)
        measured = {}
        for role, clip in clips.items():
            if clip not in glb.anims:
                entry["clips"][role] = {"clip": clip, "missing": True}
                continue
            m = measure_clip(glb, clip, root, fl_name, fr_name, leg_len)
            m["role"] = role
            if (game, clip) in CAPTURED_GROUND:
                m["foot_range_cycle_m"] = m["cycle_distance_m"]
                m["cycle_distance_m"] = CAPTURED_GROUND[game, clip]
                m["authored_speed_mps"] = round(m["cycle_distance_m"] / m["duration_s"], 4)
            measured[role] = m
            entry["clips"][role] = m
        if game in ("gaelic", "hurling"):
            floor = 0.36 if game == "hurling" else 0.45      # loops/s, as in each game's locomotionRate
            for speed in (1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 7.0, 8.0, 9.0):
                for carrying in (False, True):
                    role = c_select(speed, carrying, game)
                    m = measured.get(role)
                    if not m or m["authored_speed_mps"] <= 0:
                        continue
                    entry["coverage"].append({"carrying": carrying, **c_coverage(speed, role, m, scale_max, floor=floor)})
                    entry["coverage_honest"].append({"carrying": carrying, **c_coverage(speed, role, m, scale_max, honest=True, floor=floor)})
        report["games"][game] = entry
    return report


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--json", help="write JSON report to this path")
    args = ap.parse_args(argv)
    rep = run_audit()
    if args.json:
        Path(args.json).write_text(json.dumps(rep, indent=2) + "\n", encoding="utf-8")
    for game, entry in rep["games"].items():
        print(f"== {game} ({entry.get('glb')}) leg={entry.get('leg_length_m')}m")
        if "error" in entry:
            print(f"  ERROR {entry['error']}")
            continue
        for role, m in entry["clips"].items():
            if m.get("missing"):
                print(f"  {role:9s} clip {m['clip']!r} MISSING from GLB")
            else:
                print(f"  {role:9s} {m['clip']:12s} authored={m['authored_speed_mps']:5.2f} m/s "
                      f"step={m['step_length_m']:.3f} m steps/loop={m['steps_per_loop']} "
                      f"exc={m['max_foot_excursion_m']:.2f} m ({m['max_excursion_deg']:.0f} deg) "
                      f"dur={m['duration_s']}s capReach={m['scale_cap_reach']} capSplit45={m['scale_cap_split45']}")
        print("  slip now (m/s planted-foot): " + ", ".join(
            f"v{int(c['speed_mps'])}:{c['slip_mps']:+.2f}" for c in entry["coverage"] if not c["carrying"]))
        print("  slip honest45 (m/s):         " + ", ".join(
            f"v{int(c['speed_mps'])}:{c['slip_mps']:+.2f}" for c in entry["coverage_honest"] if not c["carrying"]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
