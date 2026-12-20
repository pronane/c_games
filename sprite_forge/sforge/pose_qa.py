"""#829 scope-4 reference-pose QA.

Checks a pose (or a motion's keys) against authored pose targets derived
from the owner's PRIVATE reference stills: silhouette spans, joint bends
and visible gaps only (stills give no timing). The stills themselves never
enter the repo - the owner (or a one-time local helper on their machine)
turns them into a targets file:

    {
      "channels":  {"elbow_R": [0, 30], "knee_L": [10, 40]},
      "bends":     {"elbow_R": [0, 30]},
      "gaps":      {"hand_L..hand_R": [0.20, 0.60]},
      "spans":     {"hand_R..head": [0.40, 0.90]}
    }

channels/bends = semantic-pose value ranges; gaps/spans = world-distance
ranges between named joints (computed from the shared-skeleton FK).
"""
from __future__ import annotations

import numpy as np

from . import rig


def _dist(st, a, b):
    ja, offa = a, (0, 0, 0)
    jb, offb = b, (0, 0, 0)
    if a not in rig.PARENT:
        raise KeyError("unknown joint %r" % a)
    return float(np.linalg.norm(rig._pt(st.world, ja, offa) - rig._pt(st.world, jb, offb)))


def check_pose(pose, targets):
    """-> report dict: per-target value, range, pass"""
    rows = []
    st = rig.evaluate(pose)
    for name, (lo, hi) in (targets.get("channels") or {}).items():
        v = pose.get(name)
        if isinstance(v, (tuple, list)):
            v = max(abs(float(x)) for x in v)
        v = None if v is None else float(v)
        rows.append({"kind": "channel", "name": name, "value": None if v is None else round(v, 2),
                     "range": [lo, hi], "pass": v is not None and lo <= v <= hi})
    for name, (lo, hi) in (targets.get("bends") or {}).items():
        v = float(pose.get(name, 0.0))
        rows.append({"kind": "bend", "name": name, "value": round(v, 2),
                     "range": [lo, hi], "pass": lo <= v <= hi})
    for key, (lo, hi) in (targets.get("gaps") or {}).items():
        a, b = key.split("..")
        v = _dist(st, a, b)
        rows.append({"kind": "gap", "name": key, "value": round(v, 3),
                     "range": [lo, hi], "pass": lo <= v <= hi})
    for key, (lo, hi) in (targets.get("spans") or {}).items():
        a, b = key.split("..")
        v = _dist(st, a, b)
        rows.append({"kind": "span", "name": key, "value": round(v, 3),
                     "range": [lo, hi], "pass": lo <= v <= hi})
    return {"rows": rows, "pass": all(r["pass"] for r in rows),
            "checked": len(rows), "note": "silhouette/bend/gap only - no timing (stills)"}


def check_path(motion, targets, n=33, kinds=None):
    """#829 AC4: the same targets enforced along the whole transition, not
    only at the key poses - the offline "hand clearance within the target".
    kinds = ("gaps", "spans") checks the clearance targets only. Returns
    pass plus the first failing samples (t + the out-of-range rows).
    """
    fails = []
    for i in range(n):
        t = i / (n - 1)
        pose, _ = motion.sample(t)
        rep = check_pose(pose, targets)
        rows = rep["rows"] if kinds is None else \
            [r for r in rep["rows"] if r["kind"] in kinds]
        if any(not r["pass"] for r in rows):
            fails.append({"t": round(t, 3),
                          "rows": [r for r in rows if not r["pass"]]})
    return {"pass": not fails, "samples": n, "failures": fails[:8]}
