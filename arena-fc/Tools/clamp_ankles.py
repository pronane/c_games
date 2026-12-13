#!/usr/bin/env python3
"""Anatomical ankle limits on every clip (Sprite Forge jointlimits, v11.53): the player GLBs and the browser rig.

Video-pose moves (SkillCorner, stock footage, the older st_/vo_ sets and the base run cycle) carried the foot in
line with the shin - 80 to 130 degrees of plantar flexion in a jog - so feet read as pointed paddles at broadcast
distance (owner, 6 Dec 2026). The foot's rotation is clamped to 35 degrees down in gait (55 in strikes of the ball) and 25 up (25 / 20 off-axis); ankle
positions are unchanged. Then the clip manifest and motion features are rebuilt (the features use the toes).
Video-pose running loops also get their hip rise-and-fall damped to 10 cm a stride (12 Dec).
Idempotent; Tools/add_capture_clips.py runs it on new moves.

    python3 Tools/clamp_ankles.py [--no-post]
"""
from __future__ import annotations

import argparse
import json
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ARENA = os.path.dirname(HERE)
sys.path.insert(0, os.path.abspath(os.path.join(ARENA, "..", "sprite_forge")))

from sforge import jointlimits as JL  # noqa: E402
from sforge import skinfit as SKF  # noqa: E402

CLIPS = os.path.join(ARENA, "Data", "models", "soccer_clips.glb")        # the clips are their own file (#557)
FILES = [CLIPS] if os.path.exists(CLIPS) else [os.path.join(ARENA, "Data", "models", n)
                                                 for n in ("soccer_player.glb", "soccer_player_web.glb")]
RIG_JSON = os.path.join(ARENA, "Data", "soccer_rig.json")


# Studio marker capture measured the feet: a runner's toe-off really reaches 40-45 degrees.  The clamp is for
# video-pose clips (they cannot see toes, 6 Dec), so studio clips keep their ankles (7 Dec, CMU extended pick).
STUDIO = ("soccer_mocap_", "soccer_cx_", "soccer_ss_", "mocap_", "cx_", "ss_")


# kneeling and leaning pitch-side poses point the foot on purpose (never clamped on main either)
POSES = ("photographer_kneel", "sub_lean")


BOB_MAX_M = 0.10
MANIFEST = os.path.join(ARENA, "Data", "clips", "clip_manifest.json")


# Sprite Forge's procedural gait loops (soccer_motions): the elbow / trunk styling applies to these only - the
# motion-captured loops already move like runners
PROCEDURAL_GAITS = ("soccer_sprint", "soccer_run", "soccer_jog", "soccer_dribble")
PROCEDURAL_GAIT_SPEEDS = {"soccer_sprint": 5.3, "soccer_run": 3.8, "soccer_jog": 2.4, "soccer_dribble": 1.8}


def _locomotion_loops():
    import json
    try:
        return {c["id"]: float(c.get("preferredSpeed") or 0) for c in json.load(open(MANIFEST))["clips"]
                if c.get("category") == "Locomotion" and c.get("loop")}
    except (OSError, ValueError, KeyError):
        return {}


# Runners rise and fall less the faster they go (vertical oscillation ~8-10 cm jogging, ~6 cm at 6 m/s,
# ~5 cm flat out: Cavanagh & Kram 1989, Morin et al. 2005).  12 Dec: in a match the head bobbed 10 cm at every
# pace (p90 14-19) - the hand-built sprint, a third of all running, bobbed 9.6.  Every running loop, studio and
# hand-built included, is held to its pace's range; walks and jogs keep the 10 cm video cap.
BOB_BY_PACE = ((5.5, 0.065), (3.5, 0.08))     # (preferred speed at or above, max hip range m)


def _bob_max(speed):
    return next((m for v, m in BOB_BY_PACE if speed >= v), BOB_MAX_M)


def _video(clip):
    return not str(clip).startswith(STUDIO) and not str(clip).endswith(POSES)



def trunk_ranges(glb_path, clips, samples=32):
    """{clip: (shoulder-vs-hip turn range, pelvic roll range)} in deg over one cycle, from the world pose."""
    import math
    from bake_clip_manifest_v2 import GlbAnimations, mat4_transform_point
    g = GlbAnimations(glb_path)
    ix = g.node_name_to_idx
    out = {}
    for c in clips:
        try:
            g.sample_clip_curves(c, samples=8)
        except Exception:
            continue
        ev, mt, _, _ = g._last_eval
        sh, rl = [], []
        for i in range(samples):
            w = ev(mt * i / samples)
            P = lambda n: mat4_transform_point(w[ix[n]], (0, 0, 0))
            l, r, a, b = P("LThigh"), P("RThigh"), P("LUpperArm"), P("RUpperArm")
            yh = math.degrees(math.atan2(l[2] - r[2], l[0] - r[0]))
            ys = math.degrees(math.atan2(a[2] - b[2], a[0] - b[0]))
            sh.append(((ys - yh + 180) % 360) - 180)
            rl.append(math.degrees(math.atan2(l[1] - r[1], math.hypot(l[0] - r[0], l[2] - r[2]))))
        out[c] = (max(sh) - min(sh), max(rl) - min(rl))
    return out


def _trunk_gains(glb_path, runs, gaits):
    """Gains for the running loops not yet measured (a loop's first gain is kept in its extras)."""
    from sforge import transplant as TP
    j, _ = SKF.read_glb(glb_path)
    todo = [a["name"] for a in j.get("animations", []) if a.get("name") in runs and a.get("name") not in gaits
            and "trunk_gain" not in a.get("extras", {})]
    return {c: TP.trunk_gains(runs[c], *r) for c, r in trunk_ranges(glb_path, todo).items()}

def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--no-post", action="store_true", help="skip the clip manifest and motion features")
    a = ap.parse_args(argv)
    for f in FILES:
        if os.path.exists(f):
            JL.clamp_rotations(f, JL.ANKLE_LIMITS, log=lambda m, f=f: print(os.path.basename(f) + " strikes: " + m),
                               only=lambda c: _video(c) and JL.is_strike(c))
            JL.clamp_rotations(f, JL.ANKLE_LIMITS_GAIT, log=lambda m, f=f: print(os.path.basename(f) + " gait: " + m),
                               only=lambda c: _video(c) and not JL.is_strike(c))
    JL.clamp_rig_json(RIG_JSON, JL.ANKLE_LIMITS, only=lambda c: _video(c) and JL.is_strike(c))
    JL.clamp_rig_json(RIG_JSON, JL.ANKLE_LIMITS_GAIT, only=lambda c: _video(c) and not JL.is_strike(c))
    # Video-pose running loops bounced the hips 14-22 cm a stride (mocap: 8-10) - owner, 12 Dec, "the head bobs
    # up and down".  Their hip height range is damped to 10 cm; jumps, headers and falls are not loops.
    loops = _locomotion_loops()
    # hand-built and warped cycles (not studio or video capture) rose and fell in a V at each foot change: smooth
    # their height to the step and its first overtone before the pace cap
    built = lambda c: c in loops and (not str(c).startswith(("soccer_mocap_", "soccer_cx_jog", "soccer_cx_run", "soccer_vo_", "soccer_sc_", "soccer_st_"))
                                      or str(c).startswith("soccer_cx_sprint_"))
    for f in FILES:
        if os.path.exists(f):
            JL.smooth_vertical(f, "Hips", 4, only=built, log=lambda m, f=f: print(os.path.basename(f) + " bob: " + m))
    JL.smooth_vertical_rig_json(RIG_JSON, "Hips", 4, only=built)
    groups = [(BOB_MAX_M, lambda c: _video(c) and c in loops and _bob_max(loops[c]) == BOB_MAX_M)]
    groups += [(m, lambda c, m=m: c in loops and _bob_max(loops[c]) == m) for _, m in BOB_BY_PACE]
    for cap, bob in groups:
        for f in FILES:
            if os.path.exists(f):
                JL.damp_vertical(f, "Hips", cap, only=bob, log=lambda m, f=f: print(os.path.basename(f) + " bob: " + m))
        JL.damp_vertical_rig_json(RIG_JSON, "Hips", cap, only=bob)
    # #758 (owner, 12 Dec: "arms outstretched at 90 degree angles and the elbows tucked into their side"): every
    # running loop swung the upper arm only behind the body; re-centre the swing (forward and back) by pace
    runs = {c: v for c, v in loops.items() if v >= 2.0 and not any(k in c for k in ("strafe", "back", "jockey", "walk", "idle", "shuffle"))}
    for f in FILES:
        if os.path.exists(f):
            JL.restyle_running_arms(f, runs, log=lambda m, f=f: print(os.path.basename(f) + " arms: " + m))
    rj = json.load(open(RIG_JSON))
    dirs = {}
    for b in rj["bones"]:
        if b["n"] in JL.SWING_BONES:
            v = [b["t"][k] - b["h"][k] for k in range(3)]
            n = sum(x * x for x in v) ** .5
            dirs[b["n"]] = [x / n for x in v]
    JL.restyle_running_arms_rig_json(RIG_JSON, runs, dirs)
    dirs_ua = dict(dirs)
    # #758 (owner, 13 Dec: "where is the player on the right left leg?"): the sprint's heel recovery reached a track
    # sprinter's 127 deg of knee bend, so from behind the shin vanished behind the body; a footballer's stays lower
    for f in FILES:
        if os.path.exists(f):
            JL.cap_running_knees(f, runs, log=lambda m, f=f: print(os.path.basename(f) + " knees: " + m))
    JL.cap_running_knees_rig_json(RIG_JSON, runs)
    # #758 (owner, 13 Dec: "arms stuck out in front ... a bit too stiff"): Sprite Forge's procedural run cycles held
    # the forearm level (the elbow opened as the arm swung forward) and the trunk square; couple the elbow to the
    # shoulder swing and give them a runner's pelvis turn and drop, shoulder counter-turn and lean rock
    from sforge import transplant as TP
    gaits = {c: v for c, v in loops.items() if c in PROCEDURAL_GAITS}
    gaits.update({c: s for c, s in PROCEDURAL_GAIT_SPEEDS.items() if c not in gaits})
    # (13 Dec: every running loop - motion-captured ones were captured from track runners, hands at the chest -
    # gets a footballer's elbow; only the procedural ones get the trunk motion)
    elbows = dict(runs)
    elbows.update(gaits)
    # (13 Dec, owner: "they don't run as stiff as that"): the other running loops get the share of the trunk motion
    # they are short of (Sprite Forge trunk_gains), measured on each loop before anything is added
    trunks = dict(runs)
    trunks.update(gaits)
    for f in FILES:
        if os.path.exists(f):
            TP.couple_elbows(f, elbows, log=lambda m, f=f: print(os.path.basename(f) + " elbows: " + m))
            TP.liven_trunk(f, trunks, gains=_trunk_gains(f, runs, gaits),
                           log=lambda m, f=f: print(os.path.basename(f) + " trunk: " + m))
    TP.couple_elbows_rig_json(RIG_JSON, elbows, dirs_ua)
    jcl, _ = SKF.read_glb(FILES[0])
    strikes = {a["name"]: a["extras"]["trunk_orig"]["t0"] for a in jcl.get("animations", [])
               if a.get("name") in trunks and "trunk_orig" in a.get("extras", {})}
    tgains = {a["name"]: a["extras"]["trunk_gain"] for a in jcl.get("animations", [])
              if a.get("name") in trunks and "trunk_gain" in a.get("extras", {})}
    TP.liven_trunk_rig_json(RIG_JSON, trunks, strikes, gains=tgains)
    # #758 (owner, 12 Dec: forearms that came away from the upper arm): the player model's skeleton is fitted to
    # where its mesh bends (sforge.skinfit); the clips file carries the same skeleton so the bake (strides, plant
    # curves) measures the body the game draws - a clip import rebuilds that file from Arena's procedural rig
    player = os.path.join(ARENA, "Data", "models", "soccer_player.glb")
    if os.path.exists(player):
        jp, _ = SKF.read_glb(player)
        wpl = SKF.world_rest(jp)
        wpl = {jp["nodes"][i]["name"]: wpl[jp["nodes"][i]["name"]] for i in jp["skins"][0]["joints"]}
        for f in FILES:
            if os.path.exists(f):
                jc, bc = SKF.read_glb(f)
                # world positions, not node offsets: the HD player (sforge.hdskel) parents the upper arm on a clavicle
                if SKF.set_rest_offsets(jc, SKF.offsets_matching(jc, wpl)):
                    SKF.write_glb(f, jc, bc)
                    print(os.path.basename(f) + ": skeleton synced to the player model's fitted joints")
    if not a.no_post:
        for cmd in (["Tools/bake_clip_manifest_v2.py", "Data/clips/clip_manifest.json", "Data/models/soccer_clips.glb"],
                    ["Tools/build_motion_features.py"]):
            subprocess.run([sys.executable] + cmd, cwd=ARENA, check=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
