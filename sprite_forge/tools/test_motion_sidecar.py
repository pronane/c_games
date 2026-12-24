#!/usr/bin/env python3
"""#829 motion-sidecar: validated, hash-recorded sidecar for the shipped squad.

Runs from repo root or sprite_forge/: `python3 sprite_forge/tools/test_motion_sidecar.py`.
"""
import hashlib
import json
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))   # sprite_forge/
ROOT = os.path.dirname(HERE)
FORGE = os.path.join(HERE, "forge.py")
sys.path.insert(0, HERE)
from sforge import motion_sidecar  # noqa: E402
from sforge.sport_profiles import resolve_asset  # noqa: E402

PLAYER = resolve_asset("gaelic", "motion_models")

FAILS = []


def check(cond, msg):
    if not cond:
        FAILS.append(msg)
        print("  FAIL", msg)
    else:
        print("  ok  ", msg)


def run(cwd, *args):
    p = subprocess.run([sys.executable, FORGE, "motion-sidecar", *args],
                       capture_output=True, text=True, cwd=cwd)
    return p.returncode, p.stdout + p.stderr


def main():
    if not PLAYER or not os.path.isfile(PLAYER):
        print("Set SPRITE_FORGE_MOTION_MODEL_GAELIC to the player GLB", file=sys.stderr)
        return 1
    with tempfile.TemporaryDirectory() as td:
        out = os.path.join(td, "gaelic_player.motion.json")

        # 1. produces a sidecar from repo root
        rc, log = run(ROOT, PLAYER, "--out", out)
        check(rc == 0 and os.path.exists(out), "repo root: sidecar produced (%s)" % log.strip()[:80])
        d = json.load(open(out))

        # 2. schema valid, no errors
        errs = motion_sidecar.validate(d)
        check(not errs, "schema validates (%s)" % errs[:3])
        check(d.get("schema") == "sforge.motion_sidecar/1", "schema version string")

        # 3. hash recorded + reproducible (byte-identical rerun)
        check(d.get("content_sha256") == motion_sidecar.content_hash(
            {k: v for k, v in d.items() if k != "content_sha256"}), "content_sha256 matches payload")
        out2 = os.path.join(td, "again.motion.json")
        rc, _ = run(ROOT, PLAYER, "--out", out2)
        check(rc == 0 and open(out, "rb").read() == open(out2, "rb").read(),
              "rerun is byte-identical (reproducible)")

        # 4. provenance
        check(d["provenance"]["source_sha256"] == hashlib.sha256(open(PLAYER, "rb").read()).hexdigest(),
              "source_sha256 is the analysed GLB")

        # 5. finger map resolves to today's C constants (Gaelic main.c wrapHand)
        left = d["rig"]["fingers_indexes"]["left"]
        right = d["rig"]["fingers_indexes"]["right"]
        order = ["index", "middle", "ring", "pinky", "thumb"]
        check([left[g]["proximal"] for g in order] == [22, 23, 25, 24, 26],
              "left finger proximals == C {22,23,25,24,26}")
        check([right[g]["proximal"] for g in order] == [27, 28, 30, 29, 31],
              "right finger proximals == C {27,28,30,29,31}")
        check(all(left[g]["middle"] == left[g]["proximal"] + 10 and left[g]["distal"] == left[g]["proximal"] + 20
                  for g in order), "middle/distal chains == C base+10/base+20")
        check(d["rig"]["tracked"]["foot_l"] == 8 and d["rig"]["tracked"]["foot_r"] == 9 and
              d["rig"]["tracked"]["hand_l"] == 20 and d["rig"]["tracked"]["hand_r"] == 21,
              "tracked bones resolve to the shipped skin order (foot 8/9, hand 20/21)")

        # 6. ball + stride constants == today's C values
        check(d["ball"]["radius_m"] == 0.11 and d["ball"]["clearance_m"] == 0.012,
              "ball defaults == C BALL_R 0.11 / ballClear 0.012")
        check(d["stride_limit"]["scale_max"] == 1.75, "stride scale_max == C GA_LEG_MAX_STRIDE_SCALE 1.75")

        # 7. action table carries today's ACTION_CLIPS values
        a = d["actions"]
        check(a["kick"]["clip"] == "kick_run" and a["kick"]["start_s"] == 0.10 and
              a["kick"]["end_s"] == 1.15 and a["kick"]["rate"] == 1.12, "kick row == C ACTION_CLIPS")
        check(a["handpass"]["clip"] == "hand_pass" and a["handpass"]["rate"] == 1.15, "handpass row == C")
        check(a["kickout"]["start_s"] == 5.00 and a["kickout"]["end_s"] == 7.20, "kickout segment == C")
        check("contact_frame" in a["kick"] and "contact_bone" in a["kick"], "kick contact measured")
        check(a["kick"]["contact_bone"] in ("foot_l", "foot_r"), "kick contact bone is a foot")
        check("contact_frame" in a["handpass"] and a["handpass"]["contact_bone"] in ("hand_l", "hand_r"),
              "handpass contact measured on a hand")
        for k, e in a.items():
            cm = d["clips"][e["clip"]]
            if "contact_frame" in e:
                check(0 <= e["contact_frame"] < cm["frames"], "contact_frame in range for %s" % k)

        # 8. locomotion measurements are plausible
        run_m = d["clips"]["run"]
        check(0.3 <= run_m.get("stride_m", 0) <= 2.5, "run stride plausible (%s)" % run_m.get("stride_m"))
        check(60 <= run_m.get("cadence_spm", 0) <= 250, "run cadence plausible (%s)" % run_m.get("cadence_spm"))
        check(bool(run_m.get("foot_contacts", {}).get("foot_l")) and
              bool(run_m.get("foot_contacts", {}).get("foot_r")), "run has both foot contact phases")
        check(bool(d["clips"]["jog"].get("foot_contacts")), "jog has contact phases")

        # 9. --check passes on the written file; fails on tampering
        rc, log = run(ROOT, PLAYER, "--check", out)
        check(rc == 0 and '"ok": true' in log, "--check accepts the fresh sidecar")
        tampered = dict(d)
        tampered["ball"] = dict(d["ball"], radius_m=0.5)
        bad = os.path.join(td, "bad.motion.json")
        json.dump(tampered, open(bad, "w"))
        rc, log = run(ROOT, PLAYER, "--check", bad)
        check(rc != 0 and '"ok": false' in log, "--check rejects a tampered sidecar")

        # 10. runs from sprite_forge/ as well (acceptance: both cwds)
        out3 = os.path.join(td, "from_sf.motion.json")
        rc, log = run(HERE, os.path.relpath(PLAYER, HERE), "--out", out3)
        check(rc == 0 and os.path.exists(out3), "sprite_forge cwd: sidecar produced")

        # 11. .grip override honoured
        grip = os.path.join(td, "g.grip")
        open(grip, "w").write("clearance_m 0.0300\n")
        out4 = os.path.join(td, "gripped.motion.json")
        rc, _ = run(ROOT, PLAYER, "--grip", grip, "--out", out4)
        d4 = json.load(open(out4))
        check(rc == 0 and d4["ball"]["clearance_m"] == 0.03, "clearance_m taken from sibling .grip")

        # 12. hurling profile: sliotar, no stride curve, no fingers, sockets,
        #     hurley_bas contacts (mirrors Hurling_3d ACTION_CLIPS)
        hurler = resolve_asset("hurling", "templates")
        if hurler and os.path.isfile(hurler):
            hout = os.path.join(td, "hurler.motion.json")
            rc, log = run(ROOT, hurler, "--profile", "hurling", "--out", hout)
            check(rc == 0 and os.path.exists(hout), "hurling profile: sidecar produced (%s)" % log.strip()[:60])
            hd = json.load(open(hout))
            check(not motion_sidecar.validate(hd), "hurling sidecar validates")
            check(hd["provenance"].get("profile") == "hurling", "provenance.profile is hurling")
            check(hd["ball"]["radius_m"] == 0.0365 and hd["ball"]["clearance_m"] == 0.012,
                  "sliotar ball 0.0365 / clearance 0.012")
            check("stride_limit" not in hd, "no stride curve for hurling")
            check("fingers_named" not in hd["rig"] and "fingers_indexes" not in hd["rig"],
                  "no finger joints in the hurler rig")
            so = {s["name"]: s["bone"] for s in hd.get("sockets", [])}
            check(so == {"helmet": "head", "hurley_grip": "R_hand",
                         "hurley": "hurley", "ball_carry": "L_hand"},
                  "hurling sockets resolve (helmet/hurley_grip/hurley/ball_carry)")
            check("hurley" in hd["rig"]["tracked"] and hd["rig"]["tracked"]["hurley"] >= 0,
                  "hurley bone tracked")
            ha = hd["actions"]
            check(len(ha) == 14 and "bounce" not in ha and "block" not in ha,
                  "14 authored rows (no bounce; block is trigger-resolved)")
            check(ha["kick"]["clip"] == "strike_overhead" and ha["kick"]["start_s"] == 0.00 and
                  ha["kick"]["end_s"] == 1.20 and ha["kick"]["rate"] == 1.00 and
                  ha["kick"]["contact"] == "hurley_bas", "kick row == Hurling ACTION_CLIPS")
            check(ha["kick"].get("contact_bone") == "hurley" and ha["kick"].get("contact_frame", -1) >= 0,
                  "hurley_bas contact measured on the hurley")
            check(ha["handpass"]["clip"] == "handpass" and ha["handpass"]["contact"] == "hand",
                  "handpass row == Hurling ACTION_CLIPS")
            check(ha["handpass"]["contact_frame"] == 9 and "contact_clip_s" not in ha["handpass"],
                  "handpass contact is the authored slap")
            check(ha["ground_kick"]["clip"] == "strike_ground" and ha["kickout"]["clip"] == "puckout",
                  "ground_kick/kickout clips == Hurling ACTION_CLIPS")

    if FAILS:
        print("motion-sidecar tests FAILED (%d)" % len(FAILS))
        return 1
    print("motion-sidecar tests passed.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
