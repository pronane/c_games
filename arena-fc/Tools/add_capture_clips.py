#!/usr/bin/env python3
"""Add one mocap source's moves (Data/mocap/<source>/_import.json) to the game without a full player rebuild.

The player GLB is built by a long chain (synthetic squad, tailoring, identities, LODs, look maps); re-running it to
add a few dozen captured moves is slow and needs the squad sources.  This appends them instead:

  * each take, baked on the Sprite Forge mannequin by Tools/soccer_motions.py (`mocap:<take>`) and retargeted onto
    Arena's 18-bone skeleton, goes into Data/models/soccer_clips.glb as soccer_<take> - every clip already there
    is kept (sforge.officials.append_clips);
  * its entry in Data/soccer_player_manifest.json (events from soccer_motions) and its keyframes in
    Data/soccer_rig.json (the browser rig);
  * then Tools/bake_clip_manifest_v2.py (plant curves, contact windows from the GLB) and
    Tools/build_motion_features.py (motion-matching rows) run, so the new moves are matched in play.

Idempotent: running it again replaces that source's clips.  `--clips soccer_run,soccer_sprint` re-bakes named
procedural clips after their keys change in Tools/soccer_motions.py, the same way.

    python3 Tools/import_matchcapture.py --source pexels MERGED_MOVES_DIR     # picks the takes
    python3 Tools/add_capture_clips.py pexels                                 # puts them in the game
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
sys.path.insert(0, HERE)

CLIPS = os.path.join(ARENA, "Data", "models", "soccer_clips.glb")       # the squad's clips (#557): appended here
MANIFEST = os.path.join(ARENA, "Data", "soccer_player_manifest.json")
RIG_JSON = os.path.join(ARENA, "Data", "soccer_rig.json")
RIG = os.path.join(ARENA, "Data", "rig_default.json")


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("source", nargs="?", default="", help="folder name under Data/mocap (pexels, veo, soccertrack ...)")
    ap.add_argument("--clips", default="", help="re-bake these Tools/soccer_motions.py clips instead (comma list, "
                    "e.g. soccer_run,soccer_sprint after changing their keys); replaced in place")
    ap.add_argument("--no-post", action="store_true", help="skip the clip-manifest bake and motion features")
    a = ap.parse_args(argv)
    import numpy as np
    from sforge import bonemap as BM
    from sforge import officials as O
    from sforge import retarget as RT
    from sforge import rigrec as RR
    import build_soccer_player as BSP
    import soccer_motions as SM

    if a.clips:
        names = [n.strip() for n in a.clips.split(",") if n.strip()]
        a.source = "procedural"
    else:
        d = os.path.join(SM.MOCAP_ROOT, a.source)
        names = ["soccer_" + t["name"] for t in SM.MOCAP_TAKES if os.path.abspath(t["dir"]) == os.path.abspath(d)]
    if not names:
        print("no takes in %s/_import.json" % a.source)
        return 1
    SM.register()
    rig_json = json.load(open(RIG))
    tgt = BSP.arena_rig(rig_json)
    tgt_rec = BSP.arena_bonemap(tgt)
    src = RR.from_mannequin(name="capture_src", clips=names)
    src_rec = BM.detect(src)
    clips, worst = {}, []
    for n in names:
        cl, rep = RT.retarget(src, src_rec, n, tgt, tgt_rec, root_motion="inplace", name=n)
        clips[n] = cl
        if (rep["mean_dir_err_deg"] or 0) > 8:
            worst.append("%s %.1f" % (n, rep["mean_dir_err_deg"]))
    print("retargeted %d %s clips (bone-direction error over 8 deg: %s)" % (len(clips), a.source, ", ".join(worst) or "none"))
    from sforge import clipsplit as CS
    O.append_clips(CLIPS, CLIPS, tgt, clips)
    size = CS.clips_glb(CLIPS, CLIPS)["bytes"]                 # thin + 16-bit the new clips; the rest pass through
    print("wrote %s (%.1f MB)" % (CLIPS, size / 1e6))

    def events(n, frames):
        ev = SM.CLIP_EVENTS.get(n, {"ball_contact": -1.0, "footsteps": [], "hit_start": -1.0, "hit_end": -1.0})
        fr = lambda x: int(round(x * (frames - 1))) if x is not None and x >= 0 else -1
        return {"ball_contact": fr(ev["ball_contact"]), "ball_contact_frac": float(ev["ball_contact"]),
                "footsteps": [fr(x) for x in ev.get("footsteps", [])],
                "hit_start": fr(ev.get("hit_start", -1.0)), "hit_end": fr(ev.get("hit_end", -1.0))}

    man = json.load(open(MANIFEST))
    man["clips"] = [c for c in man["clips"] if c["name"] not in clips] + [
        {"name": n, "loop": n in SM.LOOP_CLIPS, "category": SM.CLIP_CATEGORIES[n], "source": SM.CLIP_SOURCES[n],
         "frames": int(cl.frames), "fps": float(cl.fps), "events": events(n, int(cl.frames))} for n, cl in clips.items()]
    with open(MANIFEST, "w") as f:
        json.dump(man, f, indent=1)
    rj = json.load(open(RIG_JSON))
    r4 = lambda arr: [round(float(x), 4) for x in np.asarray(arr).ravel()]
    for n, cl in clips.items():
        t_stripped = RR.strip_root_motion(tgt, cl)
        bones = {}
        for bi, bname in enumerate(tgt.bones):
            e = {"r": r4(cl.R[:, bi])}
            if bname == "Hips":
                e["t"] = r4(t_stripped[:, bi])
            bones[bname] = e
        rj["clips"][n] = {"fps": float(cl.fps), "frames": int(cl.frames), "loop": bool(n in SM.LOOP_CLIPS),
                          "bones": bones, "events": events(n, int(cl.frames))}
    with open(RIG_JSON, "w") as f:
        json.dump(rj, f, separators=(",", ":"))
    print("manifest %d clips, browser rig %d clips" % (len(man["clips"]), len(rj["clips"])))
    subprocess.run([sys.executable, "Tools/clamp_ankles.py", "--no-post"], cwd=ARENA, check=True)   # video feet
    if not a.no_post:
        for cmd in (["Tools/bake_clip_manifest_v2.py", "Data/clips/clip_manifest.json", "Data/models/soccer_clips.glb"],
                    ["Tools/build_motion_features.py"]):
            subprocess.run([sys.executable] + cmd, cwd=ARENA, check=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
