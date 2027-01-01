#!/usr/bin/env python3
"""#702: deterministic Hurling motion-corpus coverage tests.

Cross-checks the two shipped metadata layers (game clips.json + runtime
sidecars, library hurling.manifest.json) against the #702 lifecycle list
documented in Hurling_3d/docs/MOTION_CORPUS_COVERAGE.md. No motion is
authored here: every fact is read from shipped files. Runs from the repo
root or sprite_forge/.

    python3 tools/test_hurling_corpus.py
"""
from __future__ import annotations

import glob
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
SF = os.path.dirname(HERE)
ROOT = os.path.dirname(SF)
sys.path.insert(0, SF)
from sforge.sport_profiles import resolve_asset  # noqa: E402

PASSED = 0
FINDINGS = []


def ok(cond, label):
    global PASSED
    print(("PASS " if cond else "FAIL ") + label)
    if not cond:
        raise SystemExit(1)
    PASSED += 1


def note(label, detail):
    FINDINGS.append((label, detail))
    print("NOTE " + label + ": " + detail)


def main():
    clips_path = resolve_asset("hurling", "clip_metadata")
    model_dir = os.path.dirname(resolve_asset("hurling", "motion_models") or "")
    man_path = os.path.join(ROOT, "shared", "arena_motion", "manifests", "hurling.manifest.json")
    side_paths = sorted(glob.glob(os.path.join(model_dir, "hurler_*.motion.json")))
    if not (clips_path and os.path.isfile(clips_path) and os.path.isfile(man_path) and side_paths):
        print("skipped: hurling corpus assets not found (split-out sprite_forge copy?)")
        return

    game = json.load(open(clips_path, encoding="utf-8"))
    man = json.load(open(man_path, encoding="utf-8"))
    sides = [json.load(open(p, encoding="utf-8")) for p in side_paths]
    ok(len(sides) == 3, "three shipped hurler sidecars found")

    # ---- owned source candidate, kept distinct from shipped runtime coverage
    candidate_path = os.path.join(SF, "motion_library_owned", "mz_hurling_backpedal.json")
    candidate = json.load(open(candidate_path, encoding="utf-8"))
    candidate_name = candidate.get("name")
    candidate_import = candidate.get("import", {}).get("canonical", {})
    candidate_cycle = candidate_import.get("cycle_s", [])
    candidate_license = candidate.get("licence", {})
    candidate_sources = os.path.join(
        SF, "motion_library_owned", "src", "meshy", "hurling_full"
    )
    ok(candidate_name == "mz_hurling_backpedal" and candidate.get("loop") is True,
       "owned Hurling backpedal candidate is marked looping")
    ok("Meshy AI" in candidate_license.get("author", "") and
       candidate_license.get("redistribution") == "yes",
       "owned backpedal source attribution and redistribution recorded")
    ok(all(os.path.isfile(os.path.join(candidate_sources, name))
           for name in ("backpedal.bvh", "backpedal.fbx")),
       "owned backpedal BVH and FBX source files exist")
    ok(abs(float(candidate.get("duration", -1)) - 0.6667) < 0.00005 and
       len(candidate_cycle) == 2 and
       abs(float(candidate_cycle[0]) - 0.600) < 0.0005 and
       abs(float(candidate_cycle[1]) - 1.267) < 0.0005,
       "owned backpedal import reports its duration and canonical cycle")
    ok(abs(float(candidate_import.get("cycle_mismatch", -1)) - 0.6109) < 0.00005,
       "owned backpedal import reports cycle_mismatch=0.6109")
    ok(candidate_name not in game.get("clips", {}) and
       candidate_name not in {clip.get("id") for clip in man.get("clips", [])} and
       all(action.get("clip") != candidate_name
           for side in sides for action in side.get("actions", {}).values()),
       "owned backpedal candidate is not listed in shipped runtime catalogs")

    # ---- lifecycle matrix (Hurling_3d/docs/MOTION_CORPUS_COVERAGE.md)
    # required -> (game-layer clip ids, library-layer clip ids)
    lifecycle = {
        "ground strike":   (["strike_ground"], ["ground_strike", "free"]),
        "overhead strike": (["strike_overhead"], ["strike"]),
        "solo on hurley":  (["solo_run"], ["solo"]),
        "jab / lift":      (["pickup_flick"], ["lift"]),
        "hand-pass":       (["handpass"], ["hand_pass"]),
        "catch high":      (["catch_high"], ["catch"]),
        "puck-out":        (["puckout"], ["puckout"]),
        "shoulder":        (["shoulder_charge"], ["shoulder"]),
        "hook / block":    (["block_hook"], ["hook", "block"]),
        "get-up":          (["get_up"], ["get_up"]),
        "celebrate":       (["celebrate"], ["celebrate_point", "celebrate_goal"]),
    }
    game_clips = set(game["clips"])
    lib_ids = {c["id"] for c in man["clips"]}
    for want, (g, l) in sorted(lifecycle.items()):
        ok(all(x in game_clips for x in g), "lifecycle %s: game layer %s" % (want, g))
        ok(all(x in lib_ids for x in l), "lifecycle %s: library layer %s" % (want, l))
    ok(len(game_clips) == 16, "game layer ships 16 clips")
    ok(len(man["clips"]) == 21, "library layer ships 21 clips")
    ok(man.get("version") == 1, "manifest is versioned (v1)")

    # ---- trajectory tables (requirement 1) over the library layer
    for c in man["clips"]:
        rt = c.get("root_trajectory") or {}
        ok(rt.get("space") == "facing_root_xz", "%s: root trajectory space pinned" % c["id"])
        ts = rt.get("times_s") or []
        ok(all(ts[i] < ts[i + 1] for i in range(len(ts) - 1)), "%s: trajectory times strictly increasing" % c["id"])
        finite = True
        for s in rt.get("samples") or []:
            for pair in s.get("offsets_xz") or []:
                finite = finite and all(abs(float(v)) < 1e3 for v in pair)
        ok(finite and bool(rt.get("samples")), "%s: trajectory samples finite" % c["id"])
        ok(c.get("root_motion") in ("in_place", "authored_planar"), "%s: root class known" % c["id"])
        if c.get("root_motion") == "in_place":
            ok(float(c.get("root_displacement_m", 1)) <= 0.05,
               "%s: in_place stays under 0.05 m" % c["id"])
        ok(float(c.get("root_displacement_m", -1)) >= 0, "%s: displacement non-negative" % c["id"])
        prov = c.get("provenance") or {}
        ok(bool(c.get("clip_sha256")) and bool(prov.get("origin")) and bool(prov.get("licence_spdx")),
           "%s: provenance (origin + licence) + clip hash recorded" % c["id"])

    # ---- contact annotations (requirement 2): the sidecars agree and are
    # internally consistent (contact_time_s == contact_frame / fps)
    fps = float(game["fps"])
    first = sides[0]
    for s in sides[1:]:
        ok(s["actions"] == first["actions"], "sidecar %s: actions identical to home" % s.get("schema"))
        ok(s["ball"] == first["ball"], "sidecar %s: ball identical to home" % s.get("schema"))
    ok(first["ball"].get("radius_m") == 0.0365 and first["ball"].get("clearance_m") == 0.012,
       "ball model pinned (radius 0.0365, clearance 0.012)")

    kinds = set()
    annotated = 0
    for name, a in sorted(first["actions"].items()):
        kinds.add(a.get("contact"))
        if a.get("contact") == "none":
            continue
        annotated += 1
        frame = a.get("contact_frame")
        t = a.get("contact_time_s")
        ok(frame is not None and t is not None, "%s: contact frame + time recorded" % name)
        ok(abs(t - frame / fps) < 1e-3, "%s: contact_time == frame/fps (%s)" % (name, t))
        clip = game["clips"].get(a.get("clip") or "", {})
        ok(frame < int(clip.get("frames") or 0), "%s: contact frame inside the clip" % name)
        ok(bool(a.get("contact_bone")), "%s: contact bone recorded" % name)
    ok(annotated == 7, "7 of 14 actions annotated (7 reported missing)")
    ok(kinds <= {"none", "hurley_bas", "hand", "hand_reach", "head_reach"},
       "contact kinds within the documented vocabulary (%s)" % sorted(kinds))

    # clips.json layer: contact_seconds recorded for exactly the 8 documented clips
    with_contact = {n for n, d in game["clips"].items() if d.get("contact_seconds") is not None}
    ok(len(game["clips"]) == 16 and with_contact == {
        "block_hook", "catch_high", "handpass", "pickup_flick",
        "puckout", "shoulder_charge", "strike_ground", "strike_overhead"},
       "game layer records contact_seconds on exactly the 8 documented clips")

    # the 5 known clip-vs-sidecar contact-time deltas stay reported, not gated
    deltas = 0
    action_by_clip = {}
    for a in first["actions"].values():
        if a.get("contact") != "none":
            action_by_clip.setdefault(a["clip"], a["contact_time_s"])
    for n, d in game["clips"].items():
        t = d.get("contact_seconds")
        if t is not None and n in action_by_clip and abs(t - action_by_clip[n]) > 1e-3:
            deltas += 1
    note("clip-vs-sidecar contact-time deltas", "%d documented in MOTION_CORPUS_COVERAGE.md (report-only)" % deltas)

    print("test_hurling_corpus: ALL PASS (%d checks, %d findings)" % (PASSED, len(FINDINGS)))


if __name__ == "__main__":
    main()
