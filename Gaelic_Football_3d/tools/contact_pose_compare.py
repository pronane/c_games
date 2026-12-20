#!/usr/bin/env python3
"""Compare GLB joint-centre poses at differing contact metadata times.

This samples glTF channels, not the renderer, ball, mesh or simulation; joint
positions are pelvis-relative model-space metres, not contact verdicts.
"""
import json
import math
from pathlib import Path

from inspect_shorts_skin import accessor, load_glb
from inspect_shorts_motion import sample, trs, mul
from motion_coverage import GAME, REPO, inventory

JOINTS = ("hand_l", "hand_r", "foot_l", "foot_r")


def compare(doc, blob, name, shared_fraction, meshy_fraction):
    nodes = doc["nodes"]
    joints = doc["skins"][0]["joints"]
    jointset = set(joints)
    names = {nodes[i].get("name"): i for i in joints}
    if any(n not in names for n in ("pelvis", *JOINTS)):
        raise ValueError("model lacks required joints")
    parents = {child: i for i, node in enumerate(nodes) for child in node.get("children", [])
               if child in jointset and i in jointset}
    matches = [a for a in doc["animations"] if a.get("name") == name]
    if len(matches) != 1:
        raise ValueError("missing or ambiguous clip: " + name)
    channels, end = {}, 0.0
    for channel in matches[0]["channels"]:
        target = channel["target"]
        path = target["path"]
        if target["node"] not in jointset or path not in ("translation", "rotation", "scale"):
            continue
        sampler = matches[0]["samplers"][channel["sampler"]]
        mode = sampler.get("interpolation", "LINEAR")
        if mode not in ("LINEAR", "STEP"):
            raise ValueError("unsupported interpolation")
        times = [v[0] for v in accessor(doc, blob, sampler["input"])]
        values = accessor(doc, blob, sampler["output"])
        if len(times) != len(values) or len(times) < 2 or any(a >= b for a, b in zip(times, times[1:])):
            raise ValueError("invalid animation channel")
        if (target["node"], path) in channels:
            raise ValueError("duplicate animation channel")
        channels[(target["node"], path)] = (times, values, mode)
        end = max(end, times[-1])
    if not channels or not math.isfinite(end) or end <= 0:
        raise ValueError("empty clip")

    def pose(t):
        cache = {}
        active = set()
        def world(i):
            if i in active:
                raise ValueError("cyclic joint hierarchy")
            if i not in cache:
                active.add(i)
                node = nodes[i]
                vals = []
                for path, default in (("translation", (0, 0, 0)), ("rotation", (0, 0, 0, 1)),
                                      ("scale", (1, 1, 1))):
                    ch = channels.get((i, path))
                    vals.append(sample(*ch, path, t) if ch else node.get(path, default))
                local = trs(*vals)
                cache[i] = mul(world(parents[i]), local) if i in parents else local
                active.remove(i)
            return cache[i]
        pelvis = world(names["pelvis"])
        return {n: [world(names[n])[i][3] - pelvis[i][3] for i in range(3)] for n in JOINTS}

    a, b = pose(shared_fraction * end), pose(meshy_fraction * end)
    return {"clip": name, "glb_duration_s": end, "shared_time_s": shared_fraction * end,
            "meshy_time_s": meshy_fraction * end,
            "pelvis_relative_joint_displacement_m": {
                n: math.dist(a[n], b[n]) for n in JOINTS}}


def main():
    model = GAME / "assets/models/gaelic_player.glb"
    doc, blob = load_glb(model)
    manifest = json.loads((REPO / "shared/arena_motion/manifests/gaelic.manifest.json").read_text(encoding="utf-8"))
    meshy = json.loads((GAME / "assets/models/meshy_clips.json").read_text(encoding="utf-8"))
    records = inventory([a["name"] for a in doc["animations"]], manifest, meshy)
    results = []
    for row in records["clips"]:
        for record in row["manifest"]:
            a, b = record["ball_contact_frac"], row["meshy_contact_frac"]
            if a is not None and b is not None and abs(a - b) > .05:
                results.append(compare(doc, blob, row["glb_clip"], a, b))
    print(json.dumps({"scope": "GLB joint centres at metadata fractions; not renderer or ball contact",
                      "clips": results}, indent=2, allow_nan=False))


if __name__ == "__main__":
    main()
