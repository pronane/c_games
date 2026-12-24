"""motion_sidecar.py - #829: stride / contact / grip sidecar for a rigged GLB.

`forge.py motion-sidecar <model.glb>` analyses the shipped rig + clips and
writes `<model>.motion.json`: a versioned, hashed, provenance-carrying sidecar
describing the motion facts the games currently hard-code as C constants:

  - per-clip stride length and cadence, measured from foot contacts;
  - foot-contact phases per clip (frame ranges per foot);
  - per-action ball-contact frames and the hand/foot bone names involved;
  - a named finger / palm map (no numeric bone indexes in game code);
  - ball radius and clearance target (from the sibling .grip when present);
  - the stride-limit curve constants.

Games load the sidecar; their C constants remain only as fallback. The sidecar
is reproducible: identical inputs give byte-identical output, and the file
records a content sha256 of its own payload.

See MOTION_SIDECAR_SCHEMA.md for the schema reference.
"""
import hashlib
import json
import os
import re
import struct
import sys

SCHEMA = "sforge.motion_sidecar/1"

# ---------------------------------------------------------------------------
# Seed data: mirrors today's Gaelic_Football_3d/src/main.c ACTION_CLIPS table
# and stride/grip constants. The analyser measures the contact frames and bone
# names on top of this authoring data (segment choice and playback rate are
# authoring, not measurable).
# ---------------------------------------------------------------------------

ACTION_SEED = {
    "kick":        {"clip": "kick_run", "start_s": 0.10, "end_s": 1.15, "rate": 1.12, "contact": "foot"},
    "free_kick":   {"clip": "kick_place", "start_s": 0.05, "end_s": 1.55, "rate": 1.12, "contact": "foot"},
    "kickout":     {"clip": "kick_out", "start_s": 5.00, "end_s": 7.20, "rate": 1.15, "contact": "foot"},
    "ground_kick": {"clip": "kick_place", "start_s": 0.05, "end_s": 1.55, "rate": 1.15, "contact": "foot"},
    "handpass":    {"clip": "hand_pass", "start_s": 0.15, "end_s": 1.05, "rate": 1.15, "contact": "hand"},
    "solo":        {"clip": "solo", "start_s": 0.00, "end_s": 0.50, "rate": 1.08, "contact": "foot"},
    "bounce":      {"clip": "run_ball", "start_s": 0.00, "end_s": 0.79, "rate": 1.25, "contact": "none"},
    "pickup":      {"clip": "toe_lift", "start_s": 0.00, "end_s": 0.62, "rate": 1.08, "contact": "none"},
    "tackle":      {"clip": "tackle_reach", "start_s": 0.45, "end_s": 1.15, "rate": 1.20, "contact": "none"},
    "dive":        {"clip": "dive_save", "start_s": 0.30, "end_s": 1.80, "rate": 1.15, "contact": "none"},
    "catch":       {"clip": "catch", "start_s": 0.82, "end_s": 1.70, "rate": 1.08, "contact": "none"},
    "hook":        {"clip": "hook", "start_s": 0.00, "end_s": 1.29, "rate": 1.25, "contact": "hand_reach"},
    "head_hit":    {"clip": "head_hit", "start_s": 0.00, "end_s": 0.92, "rate": 1.10, "contact": "head_reach"},
    "trip":        {"clip": "trip", "start_s": 0.00, "end_s": 0.90, "rate": 1.00, "contact": "none"},
    "fall":        {"clip": "knocked_down", "start_s": 0.00, "end_s": 1.50, "rate": 1.15, "contact": "none"},
}

# Seed data: mirrors today's Hurling_3d/src/main.c ACTION_CLIPS table. The
# clip names are the GLB animation names (Hurling's CLIP_NAMES mapping).
# GAME_ACT_BLOCK is trigger-resolved and has no authored row. contact kinds:
# "hurley_bas" = peak hurley speed (contactBy 5).
ACTION_SEED_HURLING = {
    "kick":        {"clip": "strike_overhead", "start_s": 0.00, "end_s": 1.20, "rate": 1.00, "contact": "hurley_bas"},
    "free_kick":   {"clip": "strike_ground", "start_s": 0.00, "end_s": 0.90, "rate": 1.00, "contact": "hurley_bas"},
    "kickout":     {"clip": "puckout",        "start_s": 0.00, "end_s": 1.70, "rate": 1.00, "contact": "hurley_bas"},
    "ground_kick": {"clip": "strike_ground", "start_s": 0.00, "end_s": 0.90, "rate": 1.00, "contact": "hurley_bas"},
    "handpass":    {"clip": "handpass",       "start_s": 0.00, "end_s": 0.80, "rate": 1.00, "contact": "hand", "contact_clip_s": 9 / 30},
    "solo":        {"clip": "solo_run",       "start_s": 0.00, "end_s": 0.70, "rate": 0.946, "contact": "none"},
    "pickup":      {"clip": "pickup_flick",   "start_s": 0.00, "end_s": 1.00, "rate": 1.00, "contact": "none"},
    "tackle":      {"clip": "block_hook",     "start_s": 0.00, "end_s": 0.80, "rate": 1.00, "contact": "none"},
    "dive":        {"clip": "block_hook",     "start_s": 0.00, "end_s": 0.80, "rate": 0.5128, "contact": "none"},
    "catch":       {"clip": "catch_high",     "start_s": 0.00, "end_s": 1.10, "rate": 1.00, "contact": "none"},
    "hook":        {"clip": "block_hook",     "start_s": 0.00, "end_s": 0.80, "rate": 1.00, "contact": "hand_reach"},
    "head_hit":    {"clip": "hit_react",      "start_s": 0.00, "end_s": 0.70, "rate": 1.00, "contact": "head_reach"},
    "trip":        {"clip": "shoulder_charge","start_s": 0.00, "end_s": 0.90, "rate": 1.00, "contact": "none"},
    "fall":        {"clip": "knocked_down",   "start_s": 0.00, "end_s": 1.60, "rate": 1.00, "contact": "none"},
}

ACTION_SEED_BY_PROFILE = {"gaelic": ACTION_SEED, "hurling": ACTION_SEED_HURLING,
                          "aussie": ACTION_SEED}
# Games with a presentation stride curve record it; hurling has none today.
STRIDE_PROFILES = ("gaelic", "aussie")

# Today's C constants (Gaelic main.c) that the sidecar carries as data.
STRIDE_LIMIT = {"scale_max": 1.75, "speed_min_mps": 1.0, "speed_ref_mps": 6.0}
BALL_DEFAULT = {"radius_m": 0.11, "clearance_m": 0.012}

# Finger groups: C array order is index, middle, ring, pinky, thumb; the
# numeric indexes fall out of the skin joint order (proximal, +10 middle,
# +20 distal in the 52-joint layout).
FINGER_ORDER = ["index", "middle", "ring", "pinky", "thumb"]
FINGER_NAME = {"index": "index", "middle": "middle", "ring": "ring", "pinky": "pinky", "thumb": "thumb"}
PHALANGE = {"01": "proximal", "02": "middle", "03": "distal"}

TRACK_NODES = ("pelvis", "hips", "foot_l", "foot_r", "hand_l", "hand_r", "head",
               "L_foot", "R_foot", "L_hand", "R_hand", "hurley")


# ---------------------------------------------------------------------------
# Minimal glTF reading (gaelic_clip.read_glb style) + FK sampling
# ---------------------------------------------------------------------------

def _read_glb(path):
    data = open(path, "rb").read()
    if data[:4] != b"glTF":
        raise ValueError("%s is not a GLB" % path)
    length = struct.unpack("<I", data[12:16])[0]
    doc = json.loads(data[20:20 + length])
    off = 20 + length
    blen = struct.unpack("<I", data[off:off + 4])[0]
    return doc, bytearray(data[off + 8:off + 8 + blen])


def _accessor(doc, buf, i):
    import numpy as np
    ac = doc["accessors"][i]
    bv = doc["bufferViews"][ac["bufferView"]]
    comp = {5120: np.int8, 5121: np.uint8, 5122: np.int16, 5123: np.uint16,
            5125: np.uint32, 5126: np.float32}
    dt = comp[ac["componentType"]]
    n = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4}[ac["type"]]
    off = bv.get("byteOffset", 0) + ac.get("byteOffset", 0)
    out = np.frombuffer(buf, dt, ac["count"] * n, off).reshape(ac["count"], n)
    return out.astype(float)


def _node_local(nd):
    import numpy as np
    if "matrix" in nd:
        return np.asarray(nd["matrix"], float).reshape(4, 4).T
    M = np.eye(4)
    if "translation" in nd:
        M[:3, 3] = nd["translation"]
    if "rotation" in nd:
        M[:3, :3] = _quat_mat(nd["rotation"])
    if "scale" in nd:
        M[:3, :3] = M[:3, :3] @ np.diag(nd["scale"])
    return M


def _quat_mat(q):
    import numpy as np
    x, y, z, w = [float(v) for v in q]
    return np.array([
        [1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
        [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
        [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)],
    ])


def _quat_slerp(a, b, t):
    import numpy as np
    a = np.asarray(a, float); b = np.asarray(b, float)
    d = float(np.dot(a, b))
    if d < 0:
        b = -b; d = -d
    if d > 0.9995:
        q = a + t * (b - a)
    else:
        th = np.arccos(min(1.0, d))
        q = (np.sin((1 - t) * th) * a + np.sin(t * th) * b) / np.sin(th)
    return q / np.linalg.norm(q)


class _ClipSampler:
    """Per-frame local TRS of the animated nodes, then FK world positions."""

    def __init__(self, doc, buf, anim):
        import numpy as np
        self.doc = doc
        self.np = np
        nodes = doc["nodes"]
        parent = {}
        for i, nd in enumerate(nodes):
            for c in nd.get("children", []):
                parent[c] = i
        self.parent = parent
        # FK needs parents before children (glTF node order is not guaranteed)
        order, seen = [], set()

        def visit(i):
            if i in seen:
                return
            seen.add(i)
            if i in parent:
                visit(parent[i])
            order.append(i)

        for i in range(len(nodes)):
            visit(i)
        self.order = order
        self.rest = [_node_local(nd) for nd in nodes]
        # channels per node
        self.ch = {}
        tmax = 0.0
        for c in anim["channels"]:
            s = anim["samplers"][c["sampler"]]
            times = _accessor(doc, buf, s["input"])
            out = _accessor(doc, buf, s["output"])
            node = c["target"]["node"]
            path = c["target"]["path"]
            self.ch.setdefault(node, {})[path] = (times[:, 0], out, s.get("interpolation", "LINEAR"))
            tmax = max(tmax, float(times[-1][0]))
        self.duration = tmax
        keys = max(len(v[0]) for v in sum((list(d.values()) for d in self.ch.values()), []))
        self.times = np.linspace(0.0, tmax, keys) if tmax > 0 else np.zeros(1)
        self.n = len(self.times)

    def _value(self, node, path, ti):
        import numpy as np
        d = self.ch.get(node, {})
        if path not in d:
            return None
        times, out, interp = d[path]
        if len(times) == 1:
            return out[0]
        k = int(np.searchsorted(times, ti, "right") - 1)
        k = max(0, min(k, len(times) - 2))
        t0, t1 = times[k], times[k + 1]
        f = 0.0 if t1 <= t0 else (ti - t0) / (t1 - t0)
        f = max(0.0, min(1.0, float(f)))
        if path == "rotation" and interp != "STEP":
            return _quat_slerp(out[k], out[k + 1], f)
        return out[k] + f * (out[k + 1] - out[k])

    def worlds(self):
        """-> {node_name: (n, 3) world positions}, {node_name: idx} for TRACK_NODES."""
        import numpy as np
        n = self.n
        want = {name: i for i, name in enumerate([x.get("name", "") for x in self.doc["nodes"]])}
        track = {name: want[name] for name in TRACK_NODES if name in want}
        out = {name: np.zeros((n, 3)) for name in track}
        for k in range(n):
            ti = float(self.times[k])
            W = [None] * len(self.rest)
            for i in self.order:
                L = self.rest[i].copy()
                r = self._value(i, "rotation", ti)
                if r is not None:
                    L[:3, :3] = _quat_mat(r)
                t = self._value(i, "translation", ti)
                if t is not None:
                    L[:3, 3] = t
                p = self.parent.get(i)
                W[i] = W[p] @ L if p is not None else L
            for name, idx in track.items():
                out[name][k] = W[idx][:3, 3]
        return out


# ---------------------------------------------------------------------------
# Measurement
# ---------------------------------------------------------------------------

def _phases(contact_mask):
    """Boolean mask -> list of [start, end] inclusive frame ranges."""
    phases = []
    start = None
    for i, v in enumerate(contact_mask):
        if v and start is None:
            start = i
        elif not v and start is not None:
            phases.append([start, i - 1])
            start = None
    if start is not None:
        phases.append([start, len(contact_mask) - 1])
    return phases


def _clip_metrics(sampler, worlds):
    import numpy as np
    n = sampler.n
    dur = sampler.duration if sampler.duration > 0 else 1.0
    res = {"frames": n, "duration_s": round(dur, 4), "fps": round((n - 1) / dur, 2) if n > 1 else 0.0}
    def pick(*names):
        for x in names:
            if x in worlds:
                return x
        return None
    role = {"foot_l": pick("foot_l", "L_foot"), "foot_r": pick("foot_r", "R_foot"),
            "hand_l": pick("hand_l", "L_hand"), "hand_r": pick("hand_r", "R_hand"),
            "pelvis": pick("pelvis", "hips"), "head": pick("head")}
    feet = {}
    for role_name in ("foot_l", "foot_r"):
        foot = role[role_name]
        if not foot:
            continue
        pos = worlds[foot]
        y = pos[:, 1]
        ylo = float(y.min())
        feet[foot] = (pos, (y <= ylo + 0.015).tolist())
    phases = {f: _phases(m) for f, (_, m) in feet.items()}
    if phases:
        res["foot_contacts"] = phases
    onsets = []
    for f, ph in phases.items():
        for a, b in ph:
            onsets.append((a, f))
    onsets.sort()
    if len(onsets) >= 3:
        steps = []
        dts = []
        for (a0, f0), (a1, f1) in zip(onsets, onsets[1:]):
            if f0 != f1 and f0 in worlds and f1 in worlds:   # alternate feet = one step
                p0 = worlds[f0][a0]; p1 = worlds[f1][a1]
                steps.append(float(np.hypot(p1[0] - p0[0], p1[2] - p0[2])))
            dts.append((a1 - a0) * (dur / max(1, n - 1)))
        if steps:
            res["stride_m"] = round(2.0 * float(np.mean(steps)), 4)
        if dts:
            res["cadence_spm"] = round(60.0 / max(1e-3, float(np.mean(dts))), 1)
    # events: peaks used for ball-contact detection
    events = []
    for role_name in ("foot_l", "foot_r"):
        f = role[role_name]
        if not f:
            continue
        pos = worlds[f]
        speed = np.linalg.norm(np.diff(pos, axis=0), axis=1)
        if len(speed):
            k = int(np.argmax(speed)) + 1
            events.append({"frame": k, "time_s": round(float(sampler.times[k]), 4),
                           "kind": "foot_speed_peak", "bone": f})
    if "hurley" in worlds:                    # hurling: peak hurley speed = bas contact
        pos = worlds["hurley"]
        speed = np.linalg.norm(np.diff(pos, axis=0), axis=1)
        if len(speed):
            k = int(np.argmax(speed)) + 1
            events.append({"frame": k, "time_s": round(float(sampler.times[k]), 4),
                           "kind": "hurley_speed_peak", "bone": "hurley"})
    for role_name in ("hand_l", "hand_r"):
        h = role[role_name]
        if not h:
            continue
        pos = worlds[h]
        k = int(np.argmax(pos[:, 1]))
        events.append({"frame": k, "time_s": round(float(sampler.times[k]), 4),
                       "kind": "hand_height_peak", "bone": h})
        if role["pelvis"]:
            d = np.linalg.norm(pos - worlds[role["pelvis"]], axis=1)
            k = int(np.argmax(d))
            events.append({"frame": k, "time_s": round(float(sampler.times[k]), 4),
                           "kind": "hand_reach_peak", "bone": h})
    if role["head"] and role["pelvis"]:
        d = np.linalg.norm(worlds[role["head"]] - worlds[role["pelvis"]], axis=1)
        k = int(np.argmax(d))
        events.append({"frame": k, "time_s": round(float(sampler.times[k]), 4),
                       "kind": "head_reach_peak", "bone": role["head"]})
    res["events"] = events
    return res


def _finger_map(doc):
    """Named finger/palm map + numeric skin-joint resolution."""
    skins = doc.get("skins", [])
    joints = skins[0]["joints"] if skins else []
    jnames = [doc["nodes"][j].get("name", "") for j in joints]
    jidx = {n: i for i, n in enumerate(jnames)}
    named = {"left": {"palm": "ball_l", "hand": "hand_l", "fingers": {}},
             "right": {"palm": "ball_r", "hand": "hand_r", "fingers": {}}}
    numeric = {"left": {}, "right": {}}
    for m in re.finditer(r"(index|middle|ring|pinky|thumb)_(\d\d)_([lr])\b", " ".join(jnames)):
        group, ph, side = m.group(1), m.group(2), m.group(3)
        bone = "%s_%s_%s" % (group, ph, side)
        hand = "left" if side == "l" else "right"
        named[hand]["fingers"].setdefault(group, {})[PHALANGE[ph]] = bone
        numeric[hand].setdefault(group, {})[PHALANGE[ph]] = jidx.get(bone, -1)
    return named, numeric, jidx


def _grip_clearance(grip_path):
    if grip_path and os.path.exists(grip_path):
        m = re.search(r"clearance_m\s+([0-9.]+)", open(grip_path, encoding="utf-8").read())
        if m:
            c = float(m.group(1))
            return round(min(max(c, 0.012), 0.06), 4)
    return BALL_DEFAULT["clearance_m"]


def analyze(glb_path, grip_path=None, profile="gaelic"):
    """-> validated payload dict (without content_sha256)."""
    import numpy as np
    doc, buf = _read_glb(glb_path)
    h = hashlib.sha256()
    with open(glb_path, "rb") as f:
        h.update(f.read())
    named, numeric, jidx = _finger_map(doc)
    has_fingers = any(named[s]["fingers"] for s in ("left", "right"))
    clips = {}
    for anim in doc.get("animations", []):
        name = anim.get("name") or "unnamed"
        sampler = _ClipSampler(doc, buf, anim)
        worlds = sampler.worlds()
        clips[name] = _clip_metrics(sampler, worlds)
    actions = {}
    for act, seed in ACTION_SEED_BY_PROFILE.get(profile, ACTION_SEED).items():
        entry = dict(seed)
        authored = entry.pop("contact_clip_s", None)
        cm = clips.get(seed["clip"])
        if cm:
            kind = {"foot": "foot_speed_peak", "hand": "hand_height_peak",
                    "hand_reach": "hand_reach_peak", "head_reach": "head_reach_peak",
                    "hurley_bas": "hurley_speed_peak"}.get(seed["contact"])
            ev = None
            if kind:
                cands = [e for e in cm.get("events", []) if e["kind"] == kind]
                if cands:
                    ev = max(cands, key=lambda e: abs(e["frame"]))
            if ev:
                entry["contact_frame"] = ev["frame"]
                entry["contact_time_s"] = ev["time_s"]
                entry["contact_bone"] = ev["bone"]
                if authored is not None:    # the slap, not the highest point the hand reaches
                    entry["contact_frame"] = int(round(authored * cm["fps"]))
                    entry["contact_time_s"] = round(entry["contact_frame"] / cm["fps"], 4)
        actions[act] = entry
    def _role(*names):
        for n in names:
            if n in jidx:
                return jidx[n]
        return -1
    tracked = {"foot_l": _role("foot_l", "L_foot"), "foot_r": _role("foot_r", "R_foot"),
               "hand_l": _role("hand_l", "L_hand"), "hand_r": _role("hand_r", "R_hand"),
               "pelvis": _role("pelvis", "hips"), "head": _role("head", "head")}
    if "hurley" in jidx:
        tracked["hurley"] = jidx["hurley"]
    from .sport_profiles import BALL as BALL_BY_PROFILE, PROFILES
    ball = dict(BALL_BY_PROFILE.get(profile, BALL_DEFAULT))
    ball["clearance_m"] = _grip_clearance(grip_path)
    rig = {"joints": len(jidx), "tracked": tracked}
    if has_fingers:
        rig["fingers_named"] = named
        rig["fingers_indexes"] = numeric
    sockets = [{"name": s["name"], "bone": s["bone"]}
               for s in PROFILES.get(profile, {}).get("sockets", [])]
    payload = {
        "schema": SCHEMA,
        "provenance": {
            "tool": "sprite_forge motion-sidecar",
            "source_glb": os.path.basename(glb_path),
            "source_sha256": h.hexdigest(),
            "profile": profile,
        },
        "ball": ball,
        "rig": rig,
        "clips": clips,
        "actions": actions,
    }
    if profile in STRIDE_PROFILES:
        payload["stride_limit"] = dict(STRIDE_LIMIT)
    if sockets:
        payload["sockets"] = sockets
    return payload


# ---------------------------------------------------------------------------
# Validation + hashing
# ---------------------------------------------------------------------------

REQUIRED_FINGERS = ("index", "middle", "ring", "pinky", "thumb")


def _resolve_contact(name):
    """#922: contact kind resolution against the canonical vocabulary.

    Aliases ("hurley" -> "hurley_bas") resolve; deprecated kinds are rejected
    with a migration hint; unknown kinds are rejected. Mirrors the C reader's
    contact_kind() exactly. Uses shared/arena_motion/motion_vocabulary.json
    when present (standalone Sprite Forge falls back to the built-in set).
    """
    canon = {"none", "foot", "hand", "hand_reach", "head_reach", "hurley_bas"}
    aliases = {"hurley": "hurley_bas"}
    deprecated = {"hurley_speed": "hurley_bas"}
    try:
        import json as _json
        import os as _os
        vp = _os.path.join(_os.path.dirname(_os.path.dirname(_os.path.dirname(
            _os.path.abspath(__file__)))), "..", "shared", "arena_motion", "motion_vocabulary.json")
        if _os.path.exists(vp):
            with open(vp, encoding="utf-8") as f:
                v = _json.load(f)
            canon = set(v["contact_kinds"])
            aliases = dict(v.get("contact_aliases") or {})
            deprecated = {k: d["replacement"] for k, d in (v.get("contact_deprecated") or {}).items()}
    except Exception:                                              # noqa: BLE001
        pass
    if name in canon:
        return name, None
    if name in aliases:
        return aliases[name], None
    if name in deprecated:
        return None, ("contact %r is deprecated (use %r)" % (name, deprecated[name]))
    return None, ("contact %r is not a known contact kind" % name)


def validate(payload):
    errors = []
    if payload.get("schema") != SCHEMA:
        errors.append("schema must be %s" % SCHEMA)
    for key in ("provenance", "ball", "rig", "clips", "actions"):
        if key not in payload:
            errors.append("missing section: %s" % key)
    if errors:
        return errors
    b = payload["ball"]
    if not (0.03 <= float(b.get("radius_m", 0)) <= 0.20):
        errors.append("ball.radius_m out of range")
    if not (0.012 <= float(b.get("clearance_m", 0)) <= 0.06):
        errors.append("ball.clearance_m out of range")
    sl = payload.get("stride_limit")
    if sl is not None and float(sl.get("scale_max", 0)) < 1.0:
        errors.append("stride_limit.scale_max must be >= 1")
    if "fingers_named" in payload["rig"] or "fingers_indexes" in payload["rig"]:
        for side in ("left", "right"):
            fin = payload["rig"].get("fingers_named", {}).get(side, {}).get("fingers", {})
            for g in REQUIRED_FINGERS:
                if g not in fin or "proximal" not in fin[g]:
                    errors.append("fingers_missing %s.%s" % (side, g))
            idx = payload["rig"].get("fingers_indexes", {}).get(side, {})
            for g in REQUIRED_FINGERS:
                if g not in idx or not all(k in idx[g] for k in ("proximal", "middle", "distal")):
                    errors.append("finger_indexes_incomplete %s.%s" % (side, g))
    for s in payload.get("sockets", []):
        if not s.get("name") or not s.get("bone"):
            errors.append("socket entry needs name and bone")
    for act, e in payload["actions"].items():
        clip = e.get("clip")
        if clip not in payload["clips"]:
            errors.append("action %s references unknown clip %s" % (act, clip))
            continue
        # contact kind must match the C reader's mapping exactly (#922): known
        # kinds plus the "hurley" alias resolve; deprecated/unknown kinds are
        # rejected - the C loader returns 0 for them, so the exporter must too.
        ck = e.get("contact", "none")
        canon, cerr = _resolve_contact(ck)
        if cerr:
            errors.append("action %s %s" % (act, cerr))
        cm = payload["clips"][clip]
        for k in ("contact_frame",):
            if k in e:
                f = int(e[k])
                # schema: contact_frame is -1 exactly when the action has no
                # contact event ("contact": "none"); otherwise it must land
                # inside the clip.
                if e.get("contact") == "none":
                    if f != -1:
                        errors.append("action %s contact_frame out of range" % act)
                elif not (0 <= f < int(cm["frames"])):
                    errors.append("action %s contact_frame out of range" % act)
    for name, cm in payload["clips"].items():
        for f, phases in cm.get("foot_contacts", {}).items():
            for a, b2 in phases:
                if not (0 <= a <= b2 < int(cm["frames"])):
                    errors.append("clip %s foot contact range invalid" % name)
    return errors


def content_hash(payload):
    body = json.dumps(payload, sort_keys=True, separators=(",", ":"))
    return hashlib.sha256(body.encode("utf-8")).hexdigest()


def with_hash(payload):
    out = json.loads(json.dumps(payload))
    out["content_sha256"] = content_hash(out)
    return out


def write_sidecar(payload, out_path):
    out = with_hash(payload)
    with open(out_path, "w", encoding="utf-8") as f:
        json.dump(out, f, indent=1, sort_keys=True)
        f.write("\n")
    return out


# ---------------------------------------------------------------------------
# CLI
# ---------------------------------------------------------------------------

def main(argv):
    import argparse
    p = argparse.ArgumentParser(prog="forge.py motion-sidecar",
                                description="analyse a rigged GLB into <model>.motion.json (#829)")
    p.add_argument("glb", help="player GLB with rig + clips (e.g. Gaelic_Football_3d/assets/models/gaelic_player.glb)")
    p.add_argument("--profile", default="gaelic", choices=("gaelic", "hurling", "aussie"),
                   help="sport profile: action seed + ball + sockets (default gaelic)")
    p.add_argument("--out", help="output path (default: <glb without .glb>.motion.json)")
    p.add_argument("--grip", help="optional sibling .grip file supplying clearance_m")
    p.add_argument("--check", help="validate this existing sidecar against the GLB instead of writing")
    a = p.parse_args(argv)
    try:
        if a.check:
            got = json.load(open(a.check, encoding="utf-8"))
            errors = validate(got)
            prof = got.get("provenance", {}).get("profile", "gaelic")
            want = with_hash(analyze(a.glb, a.grip, prof))
            if got.get("content_sha256") != want.get("content_sha256"):
                errors.append("content_sha256 does not match a fresh analysis of %s" % a.glb)
            print(json.dumps({"ok": not errors, "errors": errors}, indent=1))
            return 0 if not errors else 1
        payload = analyze(a.glb, a.grip, a.profile)
        errors = validate(payload)
        if errors:
            print(json.dumps({"ok": False, "errors": errors}, indent=1))
            return 1
        out = a.out or (os.path.splitext(a.glb)[0] + ".motion.json")
        written = write_sidecar(payload, out)
        print(json.dumps({"ok": True, "out": out, "profile": a.profile,
                          "content_sha256": written["content_sha256"],
                          "clips": len(payload["clips"]),
                          "actions": len(payload["actions"])}, indent=1))
        return 0
    except Exception as e:  # noqa: BLE001 - CLI boundary
        print(json.dumps({"ok": False, "errors": [str(e)]}, indent=1))
        return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
