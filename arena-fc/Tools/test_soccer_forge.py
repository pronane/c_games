#!/usr/bin/env python3
"""Portable checks for the Sprite Forge soccer player (no Godot/.NET needed).

  python3 Tools/test_soccer_forge.py

Covers: the soccer motion library (needs sprite_forge on PYTHONPATH), the
generated GLB (18 Arena joints, 67 clips, 6 kit materials), the browser rig
JSON (rig_default.json schema), the manifest (action aliases, loop flags) and
the C#/GDScript wiring.  Sections that need numpy/sforge SKIP cleanly when
they are unavailable; the file checks always run.
"""
from __future__ import annotations

import json
import os
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SF = os.path.abspath(os.path.join(ROOT, "..", "sprite_forge"))
sys.path.insert(0, SF)
sys.path.insert(0, os.path.join(ROOT, "Tools"))

PASS = FAIL = 0


def check(name, ok, detail=""):
    global PASS, FAIL
    if ok:
        PASS += 1
        print("  PASS  %s" % name)
    else:
        FAIL += 1
        print("  FAIL  %s %s" % (name, detail))


def section(s):
    print("\n== %s ==" % s)


def read_glb(path):
    d = open(path, "rb").read()
    assert d[:4] == b"glTF", "not a GLB"
    ln = struct.unpack("<I", d[12:16])[0]
    j = json.loads(d[20:20 + ln])
    off = 20 + ln
    bl = struct.unpack("<I", d[off:off + 4])[0]
    return j, d[off + 8:off + 8 + bl]


def acc_bytes(j, buf, i):
    a = j["accessors"][i]
    bv = j["bufferViews"][a["bufferView"]]
    ncomp = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}[a["type"]]
    ctype = {5126: 4, 5123: 2, 5121: 1, 5125: 4, 5122: 2, 5120: 1}[a["componentType"]]
    off = bv.get("byteOffset", 0) + a.get("byteOffset", 0)
    return buf[off:off + ctype * ncomp * a["count"]], a["count"], ncomp


def main():
    section("Soccer motion library")
    try:
        import soccer_motions as SM
        check("motion library validates", SM.validate() == [], str(SM.validate()))
        nmz = len(SM.MESHY_CLIPS)          # v11.42: Meshy Text to Motion clips (161 when sprite_forge has them all)
        check("516 soccer clips (71 + 15 Sprite Forge field-sport + 19 CMU + 55 CMU extended + 3 CMU sprint (warped) + 176 SkillCorner (84 desktop-only) + 25 own match video + 126 SoccerTrack + 21 100STYLE + 5 Pexels) + %d Meshy" % nmz,
              len(SM.ALL_CLIPS) == 516 + nmz and nmz in (0, 161), str(len(SM.ALL_CLIPS)))
        check("98 action aliases + one per Meshy move without an action (%d)" % (len(SM.ACTION_ALIASES) - 98),
              len(SM.BASE_ACTIONS) == 98 and len(SM.ACTION_ALIASES) == 98 + len(SM.MESHY_NEW_ACTIONS)
              and all(SM.ACTION_ALIASES[a].startswith("soccer_mz_") for a in SM.MESHY_NEW_ACTIONS),
              str(len(SM.ACTION_ALIASES)))
        check("v11.42: every Meshy-backed action plays a Meshy clip, locomotion keeps its clips",
              all(SM.ACTION_ALIASES[a].startswith("soccer_mz_") for a in SM.MESHY_ACTIONS if "soccer_mz_" + SM.MESHY_ACTIONS[a] in SM.MESHY_CLIPS)
              and not any(SM.ACTION_ALIASES[a].startswith("soccer_mz_") for a in SM.MESHY_REJECTED)
              and all(not SM.ACTION_ALIASES[a].startswith("soccer_mz_") for a in ("idle", "walk", "jog", "run", "sprint", "dribble")))
        core_actions = ["idle", "run", "kick", "tackle", "slide", "dive", "catch", "foul", "celebrate"]
        check("match-engine actions all aliased",
              all(a in SM.ACTION_ALIASES for a in core_actions),
              str([a for a in core_actions if a not in SM.ACTION_ALIASES]))
        check("loop clips are looping", SM.LOOP_CLIPS <= set(SM.ALL_CLIPS))
        # Sample the authored clips, not just their registration: this catches
        # a regression to the generic arms-up run cycle or prone slide pose.
        def sampled(name, count=33):
            motion = SM.LIB[name]
            return [motion.sample(i / (count - 1))[0] for i in range(count)]

        run_poses = [pose for name in ("soccer_jog", "soccer_run", "soccer_sprint")
                     for pose in sampled(name)]
        # Arm carriage and body motion of the baked run cycles against the studio mocap runs (CMU, 100STYLE):
        # elbows 21-27 cm out from the body's centre line, hands at the waist and centred on the hip, hips rising
        # and falling 8-10 cm a stride, 10 deg of lean.  (Owner, 12 Dec: "arms sticking out from their stomachs",
        # "the head bobs", "falling forward" - the old checks held the arms *in* front of the belly.)
        import math
        from bake_clip_manifest_v2 import GlbAnimations, mat4_transform_point
        glb = GlbAnimations(os.path.join(ROOT, "Data", "models", "soccer_clips.glb"))
        ix = glb.node_name_to_idx
        for name in ("soccer_jog", "soccer_run", "soccer_sprint"):
            glb.sample_clip_curves(name, samples=8)
            ev, mt, _, _ = glb._last_eval
            hy, lean, hf, hu, eo = [], [], [], [], []
            for i in range(48):
                w = ev(mt * i / 47)
                P = lambda b: mat4_transform_point(w[ix[b]], (0, 0, 0))
                hip, nk = P("Hips"), P("Neck")
                hy.append(hip[1]); lean.append(math.degrees(math.atan2(nk[2] - hip[2], nk[1] - hip[1])))
                for sd in "LR":
                    h, e = P(sd + "Hand"), P(sd + "Forearm")
                    hf.append(h[2] - hip[2]); hu.append(h[1] - hip[1]); eo.append(abs(e[0] - hip[0]))
            mean = lambda v: sum(v) / len(v)
            check("%s elbows ride at the runner's sides, not across the belly" % name, .17 <= mean(eo) <= .30,
                  "elbows %.2f m out" % mean(eo))
            # (13 Dec, owner: footballers don't run like sprinters - measured on eFootball 27 / FC 25 close-ups the
            # hands ride low, from the hip to the waist, a little in front; never up at the chest)
            check("%s hands swing low, from the hip to the waist, a little in front" % name, mean(hf) <= .30 and -.06 <= mean(hu) <= .18,
                  "hands %.2f m forward, %.2f m up" % (mean(hf), mean(hu)))
            check("%s hips rise and fall no more than 12 cm a stride" % name, max(hy) - min(hy) <= .12,
                  "%.3f m" % (max(hy) - min(hy)))
            check("%s leans like a runner, not a faller" % name, mean(lean) <= 13, "%.1f deg" % mean(lean))
        # #758 (owner, 12 Dec: "the leg run is getting stuck"): the warped CMU sprints held their last key for the
        # final fifth of every cycle (key times are phase, and were scaled with the duration), and the jockey had
        # become one held pose - both made legs freeze while the body moved.  Every gait loop's feet must keep moving
        # through the end of the cycle and over the cycle as a whole.
        manifest_clips = json.load(open(os.path.join(ROOT, "Data", "clips", "clip_manifest.json")))["clips"]
        frozen = []
        for c in manifest_clips:
            if c["category"] != "Locomotion" or not c.get("loop") or c["id"] not in glb.animations:
                continue
            glb.sample_clip_curves(c["id"], samples=8)
            ev, mt, _, _ = glb._last_eval
            feet = []
            for i in range(41):
                w = ev(mt * i / 40)
                feet.append([mat4_transform_point(w[ix[b]], (0, 0, 0)) for b in ("LFoot", "RFoot")])
            tail = max(math.dist(f[k], feet[34][k]) for f in feet[34:] for k in (0, 1))      # last 15%
            whole = max(math.dist(f[k], feet[0][k]) for f in feet for k in (0, 1))
            if tail < .01 or whole < .04:
                frozen.append("%s (tail %.3f, cycle %.3f m)" % (c["id"], tail, whole))
        check("#758 every gait loop moves its feet to the end of the cycle (no frozen tail, no held pose)",
              not frozen, ", ".join(frozen[:6]))
        # #758 (12 Dec): the plant curves read a stance foot as moving - in an in-place cycle it slides back at the
        # stride speed - so running curves peaked at 0.65-0.7 and the foot lock (>= 0.5) held each foot for half its
        # real ground time; the rest skated.  Each gait loop's foot is now fully planted for a runner's share of
        # the cycle (real duty ~0.22 sprinting to ~0.4 jogging).
        weak = []
        for c in manifest_clips:
            if c["category"] != "Locomotion" or not c.get("loop") or (c.get("strideSpeed") or 0) < 1.5:
                continue
            for side in ("plantCurveLeft", "plantCurveRight"):
                cur = c.get(side) or []
                duty = sum(1 for x in cur if x >= .5) / max(1, len(cur))
                # (match-tracking dribble carries are irregular, one long touch step: their peak is checked, not duty)
                if not cur or max(cur) < (.85 if "carry" in c["id"] else .99) or ("carry" not in c["id"] and not (.12 <= duty <= (.65 if "walk" in c["id"] else .55))):
                    weak.append("%s %s max %.2f duty %.2f" % (c["id"], side[-5:], max(cur or [0]), duty))
        check("#758 every running loop plants each foot fully for a runner's share of the stride (duty 0.12-0.55, walks to 0.65)",
              not weak, "; ".join(weak[:5]) + (" (+%d)" % (len(weak) - 5) if len(weak) > 5 else ""))
        # #758 head bob (owner, 12 Dec: "why does the head bob up and down like that"): in a match the head rose
        # and fell 10 cm at every pace; real runners' heads move ~8-10 cm jogging, ~6 at 6 m/s, ~5 flat out.  Every
        # running loop at 3.5 m/s+ keeps its head within its pace's range (hips capped, plus the spine's own sway).
        bobbing = []
        for c in manifest_clips:
            sp = float(c.get("preferredSpeed") or 0)
            if c["category"] != "Locomotion" or not c.get("loop") or sp < 3.5 or c["id"] not in glb.animations:
                continue
            glb.sample_clip_curves(c["id"], samples=8)
            ev, mt, _, _ = glb._last_eval
            hy = [mat4_transform_point(ev(mt * i / 40)[ix["Head"]], (0, 0, 0))[1] for i in range(41)]
            cap = .085 if sp >= 5.0 and "carry" not in c["id"] else .105   # (a dribble carries the ball: a run's range)
            if max(hy) - min(hy) > cap:
                bobbing.append("%s %.1f cm" % (c["id"], 100 * (max(hy) - min(hy))))
        check("#758 running loops' heads rise and fall like a runner's (<= 8.5 cm at 5 m/s+, 10.5 at 3.5+)",
              not bobbing, ", ".join(bobbing[:6]) + (" (+%d)" % (len(bobbing) - 6) if len(bobbing) > 6 else ""))
        sprint_dir = os.path.join(ROOT, "Data", "mocap", "cmu_sprint")
        bad_keys = []
        for fn in sorted(os.listdir(sprint_dir)):
            if fn.startswith("cx_sprint_") and fn.endswith(".json"):
                keys = json.load(open(os.path.join(sprint_dir, fn)))["keys"]
                if abs(keys[-1][0] - 1.0) > 1e-6 or keys[0][0] != 0:
                    bad_keys.append("%s %.3f-%.3f" % (fn, keys[0][0], keys[-1][0]))
        check("#758 warped sprint keys span the whole cycle (phase 0 to 1)", not bad_keys, ", ".join(bad_keys))
        # #758 (owner, 12 Dec: "arms outstretched at 90 degree angles and the elbows tucked into their side"): the
        # running clips swung the upper arm only behind the body (0 to -50 deg), so the bent forearm stuck out level
        # in front of an elbow pinned at the side.  A runner's upper arm swings forward as well as back, more with
        # pace: forward peak +10 deg or more, range 45+ jogging and 60+ running (world frame).
        # #758 (owner, 13 Dec: "arms stuck out in front ... a bit too stiff"): the procedural gait loops' elbows close
        # as the arm comes forward (the forearm sweeps from by the hip to the chest), and the trunk turns and drops
        for _g in ("soccer_sprint", "soccer_run", "soccer_jog", "soccer_dribble"):
            glb.sample_clip_curves(_g, samples=8)
            ev, mt, _, _ = glb._last_eval
            _A, _FA, _E, _SY, _HR = [], [], [], [], []
            for i in range(40):
                w = ev(mt * i / 40)
                P_ = lambda n: mat4_transform_point(w[ix[n]], (0, 0, 0))
                sh_, el_, wr_ = P_("LUpperArm"), P_("LForearm"), P_("LHand")
                _A.append(math.degrees(math.atan2(el_[2] - sh_[2], -(el_[1] - sh_[1]))))
                _FA.append(math.degrees(math.atan2(wr_[2] - el_[2], -(wr_[1] - el_[1]))))
                ls_, rs_, lh_, rh_ = P_("LUpperArm"), P_("RUpperArm"), P_("LThigh"), P_("RThigh")
                _SY.append(math.degrees(math.atan2(rs_[2] - ls_[2], rs_[0] - ls_[0])))
                _HR.append(math.degrees(math.atan2(rh_[1] - lh_[1], rh_[0] - lh_[0])))
            _ma, _mf = sum(_A) / len(_A), sum(_FA) / len(_FA)
            _cov = sum((a_ - _ma) * (f_ - _mf) for a_, f_ in zip(_A, _FA))
            _sweep = max(_FA) - min(_FA)
            check("#758 %s: the forearm sweeps with the arm swing (hand behind the hip, then in front of it), not held level" % _g,
                  _cov > 0 and _sweep >= 45, "forearm %+.0f..%+.0f deg" % (max(_FA), min(_FA)))
            check("#758 %s: shoulders turn 15+ deg and the pelvis drops 4+ deg a stride (not a square, rigid trunk)" % _g,
                  max(_SY) - min(_SY) >= 15 and max(_HR) - min(_HR) >= 4,
                  "shoulders %.0f deg, pelvis drop %.1f deg" % (max(_SY) - min(_SY), max(_HR) - min(_HR)))
        # #758 (owner, 13 Dec: "where is the player on the right left leg?"): the sprint kicked the heel up to a
        # track sprinter's 127 deg of knee bend, so from behind the shin vanished.  Every running loop keeps its
        # knee at 116 deg or less, and the sprint still recovers high (105+, it is a sprint).
        def _knee_max(nm):
            glb.sample_clip_curves(nm, samples=8)
            ev, mt, _, _ = glb._last_eval
            best = 0.0
            for i in range(60):
                w = ev(mt * i / 60)
                for s_ in "LR":
                    h_ = mat4_transform_point(w[ix[s_ + "Thigh"]], (0, 0, 0)); k_ = mat4_transform_point(w[ix[s_ + "Shin"]], (0, 0, 0))
                    a_ = mat4_transform_point(w[ix[s_ + "Foot"]], (0, 0, 0))
                    u_ = [k_[c] - h_[c] for c in range(3)]; v_ = [a_[c] - k_[c] for c in range(3)]
                    cs = sum(u_[c] * v_[c] for c in range(3)) / (math.sqrt(sum(x * x for x in u_)) * math.sqrt(sum(x * x for x in v_)))
                    best = max(best, math.degrees(math.acos(max(-1.0, min(1.0, cs)))))
            return best
        _runs = [c["id"] for c in manifest_clips if c.get("category") == "Locomotion" and c.get("loop")
                 and (c.get("preferredSpeed") or 0) >= 2.0
                 and not any(k in c["id"] for k in ("strafe", "back", "jockey", "walk", "idle", "shuffle"))]
        _km = {n: _knee_max(n) for n in _runs[:40] + [n for n in ("soccer_sprint", "soccer_run") if n not in _runs[:40]]}
        _worst = max(_km.items(), key=lambda kv: kv[1])
        check("#758 running loops keep a footballer's heel recovery (knee bend 116 deg or less)", _worst[1] <= 116.0,
              "%s %.0f deg" % _worst)
        check("#758 ... and the sprint still kicks the heel up (knee bend 105+ deg)", _km["soccer_sprint"] >= 105.0,
              "%.0f deg" % _km["soccer_sprint"])
        # 13 Dec (owner: "footballers running or sprinting don't run like sprinters with arms up and down"): the
        # swing is a footballer's - forward of the shoulder and back, but short: 30-62 deg, not a sprinter's 70-90
        for name, rng_min, rng_max in (("soccer_jog", 28, 48), ("soccer_run", 34, 56), ("soccer_sprint", 40, 62)):
            glb.sample_clip_curves(name, samples=8)
            ev, mt, _, _ = glb._last_eval
            pitch = []
            for i in range(40):
                w = ev(mt * i / 40)
                sh = mat4_transform_point(w[ix["LUpperArm"]], (0, 0, 0)); el = mat4_transform_point(w[ix["LForearm"]], (0, 0, 0))
                pitch.append(math.degrees(math.atan2(el[2] - sh[2], -(el[1] - sh[1]))))
            check("#758 %s upper arm swings forward and back, a footballer's short swing (forward +3 deg or more, range %d-%d)" % (name, rng_min, rng_max),
                  max(pitch) >= 3 and rng_min <= max(pitch) - min(pitch) <= rng_max, "%+.0f..%+.0f deg" % (max(pitch), min(pitch)))
        # ... and every running loop keeps the hands low: the forward hand peaks below 0.55 of the way from the hip to
        # the shoulder (eFootball 27 replay close-ups: median 0.26, p90 0.52; the track-runner mocap reached 0.9)
        _hi = []
        for c in manifest_clips:
            if not (c.get("category") == "Locomotion" and c.get("loop") and (c.get("preferredSpeed") or 0) >= 2.0
                    and not any(k in c["id"] for k in ("strafe", "back", "jockey", "walk", "idle", "shuffle"))):
                continue
            glb.sample_clip_curves(c["id"], samples=8)
            ev, mt, _, _ = glb._last_eval
            top = -9.0
            for i in range(24):
                w = ev(mt * i / 24)
                P_ = lambda n: mat4_transform_point(w[ix[n]], (0, 0, 0))
                hy = (P_("LThigh")[1] + P_("RThigh")[1]) / 2; sy = (P_("LUpperArm")[1] + P_("RUpperArm")[1]) / 2
                top = max(top, (max(P_("LHand")[1], P_("RHand")[1]) - hy) / (sy - hy))
            _hi.append((top, c["id"]))
        # #758 Sprite Forge's hair and skin checks on the shipped squad (coiled crop, deep-skinned identities)
        import subprocess
        _r = subprocess.run([sys.executable, os.path.join(ROOT, "..", "sprite_forge", "tools", "test_haircoils.py"),
                             os.path.join(ROOT, "Data", "models", "soccer_player.glb")], capture_output=True, text=True)
        check("#758 Sprite Forge hair/skin checks pass on the shipped squad (coils, 3+ deep-skinned faces)", _r.returncode == 0,
              (_r.stdout + _r.stderr)[-400:])
        # owner, 14 Dec: the short cuts are Sprite Forge hair shells - even, symmetric, off the face, no crack
        _r = subprocess.run([sys.executable, os.path.join(ROOT, "..", "sprite_forge", "tools", "test_hairshell.py"),
                             os.path.join(ROOT, "Data", "models", "soccer_player.glb"),
                             os.path.join(ROOT, "Data", "models", "soccer_player_web.glb")], capture_output=True, text=True)
        check("#758 Sprite Forge hair-shell checks pass on the shipped squad (v4, v5, v14, v16 short cuts)", _r.returncode == 0,
              (_r.stdout + _r.stderr)[-400:])
        # owner, 14 Dec: facial hair from Sprite Forge recipes (the moustache was "marker scribbling")
        _r = subprocess.run([sys.executable, os.path.join(ROOT, "..", "sprite_forge", "tools", "test_facialhair.py"),
                             os.path.join(ROOT, "Data", "models", "soccer_player.glb"),
                             os.path.join(ROOT, "Data", "models", "soccer_player_web.glb")], capture_output=True, text=True)
        check("#758 Sprite Forge facial-hair checks pass on the shipped squad (v1, v2, v5, v14)", _r.returncode == 0,
              (_r.stdout + _r.stderr)[-400:])
        # owner, 14 Dec: "fix the reason it happened" - stored tones; no painted hair under or round generated hair
        _r = subprocess.run([sys.executable, os.path.join(ROOT, "..", "sprite_forge", "tools", "test_scalpclean.py"),
                             os.path.join(ROOT, "Data", "models", "soccer_player.glb")], capture_output=True, text=True)
        check("#758 every face has a stored tone and no painted hair shows under or round its generated hair", _r.returncode == 0,
              (_r.stdout + _r.stderr)[-400:])
        # owner, 19 Dec: "the mouth and chin is terrible and the knee comes out over the sock" - the clean squad's shape
        _r = subprocess.run([sys.executable, os.path.join(ROOT, "..", "sprite_forge", "tools", "test_clean_squad.py"),
                             os.path.join(ROOT, "Data", "models", "soccer_player.glb")], capture_output=True, text=True)
        check("#758 the clean squad: mouths and chins their own, hair off the ears, no skin through the socks", _r.returncode == 0,
              (_r.stdout + _r.stderr)[-400:])
        # owner, 19 Dec: "considerable issues with the jerseys and collar and around the shorts" - new kit made from the
        # body (sforge.garment): shirt worn over the shorts, clean openings, LODs, skin under the shorter sleeves
        _r = subprocess.run([sys.executable, os.path.join(ROOT, "..", "sprite_forge", "tools", "test_garment.py"),
                             os.path.join(ROOT, "Data", "models", "soccer_player.glb")], capture_output=True, text=True)
        check("#758 the new kit: shirt over the shorts, no waistband through it, within budget, LODs, arm skin whole",
              _r.returncode == 0, (_r.stdout + _r.stderr)[-400:])
        _worst = max(_hi)
        _over = [n for v, n in _hi if v > .55]
        check("#758 running loops keep a footballer's low hands: 95%+ peak under 0.55 of hip-to-shoulder, none over 0.65",
              _worst[0] <= .65 and len(_over) <= .05 * len(_hi), "worst %s %.2f; over 0.55: %s" % (_worst[1], _worst[0], _over))
        # 13 Dec (owner: footballers "don't run as stiff as that"): every running loop turns its shoulders against
        # its hips and rolls its pelvis - a third of the motion-captured loops were square and upright
        sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
        from clamp_ankles import trunk_ranges
        _runs = [c["id"] for c in manifest_clips
                 if c.get("category") == "Locomotion" and c.get("loop") and (c.get("preferredSpeed") or 0) >= 2.0
                 and not any(k in c["id"] for k in ("strafe", "back", "jockey", "walk", "idle", "shuffle"))]
        _tr = trunk_ranges(os.path.join(ROOT, "Data", "models", "soccer_clips.glb"), _runs)
        _stiff = sorted((round(t), round(r, 1), c) for c, (t, r) in _tr.items() if t < 19 or r < 4)
        _wild = sorted((round(t), round(r, 1), c) for c, (t, r) in _tr.items() if t > 60 or r > 18)
        check("#758 every running loop has a loose trunk: shoulders turn 19+ deg against the hips, pelvis rolls 4+ deg",
              len(_tr) == len(_runs) and not _stiff, "%d loops; stiff: %s" % (len(_tr), _stiff[:6]))
        check("#758 ... and none overdoes it (turn under 60 deg, roll under 18 deg)", not _wild, str(_wild[:6]))
        # Real running reaches ~15-20 deg of hip extension against 60-70 of flexion: a symmetric swing put the
        # trailing thigh out near flat and players looked like they were lunging (#758, 7 Dec).
        for name in ("soccer_run", "soccer_sprint"):
            hip = [pose[side][0] for pose in sampled(name) for side in ("leg_L", "leg_R")]
            check("%s thigh swings further in front of the hip than behind it" % name,
                  -min(hip) <= .5 * max(hip), "front %.0f deg, behind %.0f deg" % (max(hip), -min(hip)))

        slide = SM.LIB["soccer_slide_tackle"].sample(0.5)[0]
        hips = slide.get("hips", (0, 0, 0))
        neck = slide.get("neck", (0, 0, 0))
        lead = slide.get("leg_L", (0, 0, 0))
        trail = slide.get("leg_R", (0, 0, 0))
        check("slide keeps the head lifted", neck[0] >= 0, "neck pitch %.1f" % neck[0])
        check("slide leads with the extended foot", lead[0] > trail[0]
              and slide.get("knee_L", 0) < slide.get("knee_R", 0),
              "hips=%s lead=%s trail=%s" % (hips, lead, trail))
        check("slide rolls onto the side instead of diving head-first", hips[2] >= 45
              and neck[0] >= 0, "hips=%s neck=%s" % (hips, neck))
        check("slide arms do not reach ahead of the head",
              max(abs(slide.get("arm_L", (0,))[0]), abs(slide.get("arm_R", (0,))[0])) < 60,
              "arms=%s/%s" % (slide.get("arm_L"), slide.get("arm_R")))
        check("slide stays out of a prone face-down pose", slide.get("flat", 1.0) > 0.9)
    except ImportError as e:
        print("  SKIP  sprite_forge not importable (%s)" % e)

    section("Generated GLB (desktop)")
    glb = os.path.join(ROOT, "Data", "models", "soccer_player.glb")
    check("soccer_player.glb exists", os.path.isfile(glb))
    if os.path.isfile(glb):
        j, buf = read_glb(glb)
        names = [n.get("name", "?") for n in j["nodes"]]
        joints = [names[i] for i in j["skins"][0]["joints"]]
        arena = json.load(open(os.path.join(ROOT, "Data", "rig_default.json")))
        arena_bones = [b["n"] for b in arena["bones"]]
        # #758 (owner, 12 Dec: "the proper game skeleton"): Arena's 18 bones, in order, then sforge.hdskel's 45
        from sforge import hdskel as _HD
        check("GLB skeleton is Arena's 18 bones then the HD game skeleton's 45 (63)",
              joints[:18] == arena_bones and joints[18:] == [b for b, _ in _HD.hd_bone_list()], str(joints))
        # The clips live in their own file (#557), shared by the desktop and web models.
        clips = os.path.join(ROOT, "Data", "models", "soccer_clips.glb")
        check("soccer_clips.glb exists and the model carries no clips of its own",
              os.path.isfile(clips) and not j.get("animations"))
        jc = read_glb(clips)[0] if os.path.isfile(clips) else {"animations": [], "nodes": [], "skins": [{"joints": []}]}
        cnames = [n.get("name", "?") for n in jc["nodes"]]
        check("the clips file has the model's skeleton (same joint names, no meshes)",
              [cnames[i] for i in jc["skins"][0]["joints"]] == joints[:18] and not jc.get("meshes"))
        anims = [a["name"] for a in jc.get("animations", [])]
        check("the clips file carries 537 clips (516 soccer + 12 officials signals + 9 pitch-side) + the Meshy clips",
              len(anims) in (537, 537 + 161), str(len(anims)))
        check("every clip animates every bone",
              bool(anims) and all(len(a["channels"]) >= 18 for a in jc["animations"]),
              str(min((len(a["channels"]) for a in jc["animations"]), default=0)))
        # Realistic look (ported from #133): the MakeHuman squad's identities, one mesh node per
        # part ("v0_body", "v0_jersey" ...), on Arena's 18 bones; kit slots flat (tinted per club),
        # skin / eye / hair atlases embedded.
        mats = [m.get("name") for m in j.get("materials", [])]
        check("GLB has the four flat kit materials and textured skin", all(k in mats for k in ("jersey", "shorts", "socks", "boots"))
              and any(m.startswith("skin_") for m in mats) and len(j.get("images", [])) >= 5, str(mats))
        mesh_nodes = {n["name"]: n for n in j["nodes"] if "mesh" in n}
        ids = sorted({nm[:3] for nm in mesh_nodes if nm[:1] == "v" and nm[2:3] == "_"})
        check("GLB carries several identities, each with body and kit", len(ids) >= 3 and all(
              (v + p) in mesh_nodes for v in ids for p in ("body", "jersey", "shorts", "socks", "boots")), str(ids))
        def prim_of(nm):
            return j["meshes"][mesh_nodes[nm]["mesh"]]["primitives"][0]
        pos = {nm: j["accessors"][prim_of(nm)["attributes"]["POSITION"]] for nm in mesh_nodes}
        body = pos[ids[0] + "body"]
        gmin, gmax = body["min"], body["max"]
        check("mesh stands on the ground (min y ~ 0)", abs(gmin[1]) < 0.02, str(gmin))
        check("mesh height ~1.75 m", 1.6 < gmax[1] < 1.95, str(gmax))
        check("GLB mesh is full-body (x spans both sides)", gmin[0] < -0.2 and gmax[0] > 0.2, "%s..%s" % (gmin[0], gmax[0]))
        # the base meshes only: LOD levels and optional layers (keeper / staff garments) ride along hidden
        base = [nm for nm in mesh_nodes if nm.startswith(ids[0]) and "_lod" not in nm
                and not any(x in nm for x in ("_sleeves", "_gloves", "_trousers"))]
        tris = sum(j["accessors"][prim_of(nm)["indices"]]["count"] for nm in base) // 3
        check("an identity is a real-detail mesh (20k-60k tris)", 20000 <= tris <= 60000, str(tris))
        jersey_acc = pos[ids[0] + "jersey"]
        check("jersey layer sits on the torso", jersey_acc["min"][1] > 0.5 and jersey_acc["max"][1] < 1.65,
              "%s..%s" % (jersey_acc["min"][1], jersey_acc["max"][1]))
        check("boots layer sits at the feet", pos[ids[0] + "boots"]["max"][1] < 0.3, str(pos[ids[0] + "boots"]["max"][1]))
        check("realistic body conformed to Arena's bind pose (arms within 45 cm of the centre line)",
              body["min"][1] < 0.05 and max(abs(gmin[0]), abs(gmax[0])) < 0.45, "x %s..%s" % (gmin[0], gmax[0]))
        prim = prim_of(ids[0] + "body")
        wraw, wn, _ = acc_bytes(j, buf, prim["attributes"]["WEIGHTS_0"])
        import array
        wacc = j["accessors"][prim["attributes"]["WEIGHTS_0"]]
        if wacc["componentType"] == 5121:                 # normalized bytes (Sprite Forge tailor since #758): /255
            w = [b / 255.0 for b in wraw[:wn * 4]]
        elif wacc["componentType"] == 5123:
            w = array.array("H"); w.frombytes(wraw[:wn * 4 * 2]); w = [x / 65535.0 for x in w]
        else:
            w = array.array("f")
            w.frombytes(wraw[:wn * 4 * 4])
        sums = [sum(w[i * 4:(i + 1) * 4]) for i in range(min(wn, 200))]
        check("skin weights sum to 1", all(abs(s - 1) < 1e-3 for s in sums))

    section("Browser rig JSON")
    rig_path = os.path.join(ROOT, "Data", "soccer_rig.json")
    check("soccer_rig.json exists", os.path.isfile(rig_path))
    if os.path.isfile(rig_path):
        d = json.load(open(rig_path))
        arena = json.load(open(os.path.join(ROOT, "Data", "rig_default.json")))
        check("rig JSON has the ProceduralRig3D schema",
              all(k in d for k in ("bones", "pos", "nrm", "uv", "bi", "w", "mats", "idx")))
        # #758: the player's skeleton is fitted to its own mesh (sforge.skinfit); Arena's procedural fallback rig
        # keeps the joints its own mesh was built on - the same bones, in different places
        check("rig JSON skeleton has rig_default.json's bones and hierarchy",
              [(b["n"], b["p"]) for b in d["bones"]] == [(b["n"], b["p"]) for b in arena["bones"]])
        if os.path.isfile(glb):
            sys.path.insert(0, os.path.join(ROOT, "..", "sprite_forge"))
            from sforge import skinfit as SKF
            jp, bp = SKF.read_glb(glb)
            wp = SKF._world_positions(jp)
            off = max(max(abs(a - c) for a, c in zip(b["h"], wp[b["n"]])) for b in d["bones"] if b["n"] in wp)
            check("rig JSON joints are the player model's (browser and desktop bend in the same places)", off < .002, "%.4f m" % off)
            # the bug itself: every limb joint where the mesh bends - its skin hands over from one bone to the next
            ring = SKF.ring_centres(jp, bp, "v0_body")
            miss = {k: abs(wp[k][1] - v[1]) for k, v in ring.items()}
            check("#758 every limb joint of the player sits where its mesh bends (within 2 cm; was 5-11 cm above)",
                  max(miss.values()) < .02, ", ".join("%s %.3f" % kv for kv in miss.items() if kv[1] >= .02))
            jc0 = SKF.read_glb(os.path.join(ROOT, "Data", "models", "soccer_clips.glb"))[0]
            oc, op = SKF.world_rest(jc0), SKF.world_rest(jp)
            check("#758 the clips file's skeleton is the player's fitted one (the bake measures the body drawn)",
                  all(max(abs(a - b) for a, b in zip(oc[k], op[k])) < 1e-4 for k in wp if k in oc))
        verts = len(d["pos"]) // 3
        check("rig JSON vertex counts agree",
              len(d["nrm"]) == verts * 3 and len(d["uv"]) == verts * 2
              and len(d["bi"]) == verts * 4 and len(d["w"]) == verts * 4)
        check("rig JSON bone indices in range", max(d["bi"]) < len(d["bones"]) and min(d["bi"]) >= 0)
        ws = [sum(d["w"][i * 4:(i + 1) * 4]) for i in range(min(verts, 200))]
        check("rig JSON weights sum to 1", all(abs(s - 1) < 1e-3 for s in ws))
        # Bind-pose arms hang at the sides: the sculpt's A-pose arms used to be
        # skinned to a hanging-arm skeleton, adding ~35-55 deg to every clip.
        xs = [abs(d["pos"][i * 3]) for i in range(verts)]
        check("mesh is in Arena's bind pose (arms down, half-width <= 0.32 m)", max(xs) <= 0.32,
              "half-width %.3f m" % max(xs))
        check("rig JSON material slots are Arena slots", set(d["mats"]) <= {0, 1, 2, 3, 6, 8}, str(d["mats"]))
        tris = sum(len(t) for t in d["idx"]) // 3
        check("rig JSON triangle budget", 8000 < tris <= 20000, str(tris))
        # Baked clips: the Web template has no glTF module, so the browser
        # plays these keyframes instead of the GLB.
        check("rig JSON bakes the clip keyframes", "clips" in d)
        if "clips" in d:
            clips = d["clips"]
            check("baked clips cover the manifest", set(clips) == set(man["clips"]) if "man" in dir() else len(clips) == 516)
            loco = ("soccer_idle", "soccer_walk", "soccer_jog", "soccer_run",
                    "soccer_sprint", "soccer_dribble", "soccer_run_ball")
            check("baked locomotion clips loop",
                  all(clips[c]["loop"] for c in loco if c in clips))
            check("baked one-shots do not loop",
                  not clips["soccer_kick_place"]["loop"] and not clips["soccer_celebrate"]["loop"])
            check("baked clip quaternions are normalized",
                  all(abs(sum(x * x for x in clips["soccer_run"]["bones"]["Hips"]["r"][:4]) - 1) < 0.01
                      for _ in [0]))
            check("baked clips carry fps/frames",
                  clips["soccer_run"]["fps"] == 30.0 and clips["soccer_run"]["frames"] == 31)
            check("baked clips carry Hips translation",
                  "t" in clips["soccer_run"]["bones"]["Hips"])
            # Phase 0.1: every baked clip carries its event frames.
            check("baked clips carry event frames",
                  all("events" in c and "ball_contact_frac" in c["events"] for c in clips.values()))
            check("ball clips carry a contact frame",
                  all(clips[c]["events"]["ball_contact"] >= 0 for c in
                      ("soccer_short_pass", "soccer_shoot", "soccer_volley",
                       "soccer_header", "soccer_chest_control", "soccer_trap")))
            check("locomotion clips carry footsteps",
                  all(clips[c]["events"]["footsteps"] for c in
                      ("soccer_walk", "soccer_run", "soccer_sprint")))

    section("Manifest")
    man_path = os.path.join(ROOT, "Data", "soccer_player_manifest.json")
    check("manifest exists", os.path.isfile(man_path))
    if os.path.isfile(man_path):
        man = json.load(open(man_path))
        glb_clips = [a["name"] for a in j.get("animations", [])] if "j" in dir() else []
        check("manifest lists every GLB clip (at least 345: 333 soccer + 12 officials)",
              len(man["clips"]) >= 354 and (not glb_clips or sorted(c["name"] for c in man["clips"]) == sorted(glb_clips)),
              str(len(man["clips"])))
        check("manifest aliases cover match actions",
              all(a in man["action_aliases"] for a in
                  ("idle", "run", "kick", "tackle", "slide", "dive", "catch", "foul", "celebrate")))
        glb_mats = [m.get("name") for m in j.get("materials", [])] if "j" in dir() else man["materials"]
        check("manifest material list matches the GLB", man["materials"] == glb_mats, str(man["materials"]))
        check("manifest names the look and the identity prefixes",
              man.get("look") == "realistic" and man.get("variant_prefixes") and all(p.endswith("_") for p in man["variant_prefixes"]))
        check("manifest clips carry event frames",
              all("events" in c and "ball_contact_frac" in c["events"] for c in man["clips"]))
        check("manifest aliases include Phase 0 actions",
              all(a in man["action_aliases"] for a in
                  ("volley", "header", "chest_control", "trap", "parry", "cut")))
        # 8.4: every action the engine emits for a skill move, a special strike or
        # violent conduct plays a clip authored for it (they used to fall back to
        # a cut / toe flick / fist shot / jumping header).
        import re
        skills_cs = open(os.path.join(ROOT, "Scripts", "Core", "SkillMoves.cs")).read()
        engine_actions = set(re.findall(r'"(skill_[a-z_]+)"', skills_cs)) | {
            "thigh_control", "chip_shot", "trivela", "bicycle", "punch", "headbutt", "keeper_penalty_set"}
        stand_ins = {"soccer_change_direction", "soccer_toe_lift", "soccer_fist_shoot", "soccer_header", "soccer_kick_place"}
        bad = sorted(a for a in engine_actions
                     if man["action_aliases"].get(a) in (None, *stand_ins))
        check("every skill / special-strike / conduct action has its own clip", not bad, str(bad))
        clip_names = {c["name"] for c in man["clips"]}
        check("those clips are in the GLB manifest",
              all(man["action_aliases"][a] in clip_names for a in engine_actions if a in man["action_aliases"]))

    section("Runtime wiring (static checks)")
    soccer_cs = open(os.path.join(ROOT, "Scripts", "Godot", "SoccerClipRig.cs")).read()
    factory = open(os.path.join(ROOT, "Scripts", "Godot", "RigFactory.cs")).read()
    world = open(os.path.join(ROOT, "Scripts", "Godot", "World3D.cs")).read()
    boot = open(os.path.join(ROOT, "Web", "BrowserBoot.gd")).read()
    match_cs = open(os.path.join(ROOT, "Scripts", "Core", "Match.cs")).read()
    check("C# rig drives the GLB animation player",
          "AnimationPlayer" in soccer_cs and "GltfDocument" in soccer_cs)
    check("C# loader plays clips from PlayerState",
          "SelectClip" in soccer_cs)
    # FIFA-style locomotion: cadence matched to ground speed per clip
    # (foot speed ~= ground speed), blend-space clip selection, phase sync,
    # foot-planting IK, look-at/reach and archetype biases (Phase 1).
    check("locomotion cadence matches ground speed",
          "NaturalRate" in soccer_cs and "speed / (nat" in soccer_cs)
    check("blend-space clip selection", "SelectClip" in soccer_cs and "SelectDirectionalClip" in soccer_cs)
    check("phase sync on clip switch", "_phase" in soccer_cs and "startPhase" in soccer_cs)
    check("non-contact one-shots fit the match action window",
          "clipDur / p.ActionDuration" in soccer_cs and "Other one-shots" in soccer_cs)
    check("foot-planting IK", "SolveTwoBone" in soccer_cs and "ShortestArc" in soccer_cs)
    check("look-at and reach", "UpdateLookAt" in soccer_cs and "UpdateReach" in soccer_cs)
    check("archetype biases", "SetArchetype" in soccer_cs and "Archetype.Explosive" in soccer_cs)
    check("body lean/roll from acceleration", "UpdateLean" in soccer_cs)
    check("RigFactory attaches the soccer player", "AttachSoccer" in factory)
    check("RigAnimator routes to clips", "rig.Soccer.Update" in world)
    check("browser loads the sculpted rig", "soccer_rig.json" in boot)
    # Browser clip playback mirrors the desktop cadence matching.
    check("browser plays baked clips", "animate_clip" in boot and "clips_data" in boot)
    check("browser cadence matches ground speed",
          "CLIP_NATURAL" in boot and "speed / nat" in boot)
    check("browser locomotion bands have hysteresis",
          "clip_select_locomotion" in boot)
    check("browser falls back to procedural gait", "animate_rig(r" in boot)
    # Phase 0: event-synced ball release/capture, first-touch selection,
    # speed-scaled dribble lead, turn-rate clip selection and keeper parry.
    check("C# syncs ball release to the contact frame",
          "FirePending" in match_cs and "ActionContactAt" in match_cs)
    check("C# selects first-touch by ball height/speed",
          '"chest_control"' in match_cs and '"trap"' in match_cs and '"header"' in match_cs)
    check("C# scales dribble lead by speed",
          "Lerp(0.15f, 0.60f" in match_cs)
    # (#207: hot or stretching saves are parried; shots at him at a sane pace are held)
    check("C# parries hot shots",
          '"parry"' in match_cs and "PCatch" in open(os.path.join(ROOT, "Scripts", "Core", "KeeperModel.cs"), encoding="utf-8").read())
    check("desktop selects turns by turn rate",
          '"soccer_turn"' in soccer_cs and "turnRate" in soccer_cs)
    check("desktop directional clips", '"soccer_strafe_l"' in soccer_cs and '"soccer_backpedal"' in soccer_cs)
    check("browser syncs ball release to the contact frame",
          "fire_pending" in boot and "pending" in boot)
    check("browser selects first-touch by ball height/speed",
          '"chest_control"' in boot and '"trap"' in boot and '"header"' in boot)
    check("browser scales dribble lead by speed",
          "lerpf(0.15, 0.60" in boot)
    check("browser parries hot shots",
          '"parry"' in boot and "spd > 18.0" in boot)
    check("browser selects turns by turn rate",
          '"soccer_turn"' in boot and "turn_rate" in boot)
    # Phase 1: blend space, directional clips, archetypes, foot IK, look/reach.
    check("browser blend-space directional clips",
          '"soccer_strafe_l"' in boot and '"soccer_backpedal"' in boot and '"soccer_jockey"' in boot)
    check("browser archetype biases", "ARCHETYPE_BIAS" in boot and "archetype" in boot)
    check("browser foot-planting IK", "apply_foot_ik" in boot and "solve_two_bone" in boot)
    check("browser look-at and reach", "apply_look_reach" in boot)
    # Phase 2: gameplay depth — first touch, dribble, passing, shooting,
    # defending, keeper AI, off-ball AI, set pieces, presets.
    check("C# first-touch quality", "FirstTouchQuality" in match_cs and "pressure" in match_cs)
    check("C# dribble momentum/burst", "DribbleMomentum" in match_cs and "DribbleBurstCd" in match_cs)
    check("C# pass types", "PassType" in match_cs and "Driven" in match_cs and "Threaded" in match_cs)
    check("C# shot types", "ShotType" in match_cs and "Placement" in match_cs and "Volley" in match_cs)
    check("C# jockey/contain", "JockeyState" in match_cs and "jockey" in match_cs.lower())
    check("C# keeper angle-cutting", "angle" in match_cs.lower() and "rush" in match_cs.lower())
    check("C# off-ball runs", "RunType" in match_cs and "overlap" in match_cs.lower())
    check("C# set-piece routines", "isCorner" in match_cs and "isThrowIn" in match_cs)
    check("C# match presets", "MatchPreset" in match_cs and "Authentic" in match_cs)
    check("browser first-touch quality", "first_touch" in boot and "quality" in boot)
    check("browser pass types", '"threaded"' in boot and '"lofted"' in boot and '"chip"' in boot)
    check("browser shot types", '"placement"' in boot and '"volley"' in boot and '"power"' in boot)
    check("browser jockey", '"jockey"' in boot)
    check("browser keeper punch", '"punch"' in boot)
    # Phase 3: presentation and platform.
    check("C# quality presets", "QualityPreset" in match_cs and "DetectQuality" in open(os.path.join(ROOT, "Scripts", "Godot", "World3D.cs")).read())
    check("C# replay recorder", "ReplayRecorder" in open(os.path.join(ROOT, "Scripts", "Core", "ReplayRecorder.cs")).read())
    check("C# game modes", "GameMode" in open(os.path.join(ROOT, "Scripts", "Godot", "GameApp.cs")).read())
    check("C# match analysis", "MatchAnalysis" in open(os.path.join(ROOT, "Scripts", "Core", "MatchAnalysis.cs")).read())
    check("pitch shader has wear/wet", "wear_amount" in open(os.path.join(ROOT, "Shaders", "pitch.gdshader")).read())
    check("ball shader has spin blur", "spin_blur" in open(os.path.join(ROOT, "Shaders", "ball.gdshader")).read())
    check("net shader has ripple", "ripple" in open(os.path.join(ROOT, "Shaders", "net.gdshader")).read())
    check("audio has crowd ambience", "ambience" in open(os.path.join(ROOT, "Scripts", "Core", "Audio", "ProceduralAudio.gd")).read())
    # Phase 3.9: ML blend weights.
    check("C# blend learner", "BlendLearner" in open(os.path.join(ROOT, "Scripts", "Core", "BlendLearner.cs")).read())
    check("builder exists", os.path.isfile(os.path.join(ROOT, "Tools", "build_soccer_player.py")))

    # 7 Dec: identities built at other heights bent their arms, neck and torso away from the shared skeleton's joints
    # ("arms unusually long or awkward when running").  Every identity's bend points must sit on v0's (sforge.refit).
    try:
        sys.path.insert(0, os.path.join(ROOT, "..", "sprite_forge"))
        from sforge import refit as RF
        from sforge.glbpack import read_glb as _rg
        jj, bb = _rg(os.path.join(ROOT, "Data", "models", "soccer_player.glb"))
        from sforge import hdskel as _HD2
        rings, _, _, _ = RF.measure(jj, bb, core=_HD2.CORE)   # the core bones' bend points (HD bones are split from them)
        worst = {k: max(RF.offsets_cm(v, rings["v0"]).values() or [0]) for k, v in rings.items()}
        bad = {k: round(v, 1) for k, v in worst.items() if v > 3.5}
        check("every identity's joints sit within 3.5 cm of v0's (no stretched limbs when animated)", not bad, str(bad))
    except ImportError as e:
        print("  SKIP  identity joint-fit check (%s)" % e)

    print("\nRESULT: %d passed, %d failed" % (PASS, FAIL))
    return 0 if FAIL == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
