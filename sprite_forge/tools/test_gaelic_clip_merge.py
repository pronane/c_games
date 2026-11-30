#!/usr/bin/env python3
"""The Gaelic player keeps its skeleton, clips and parts when one clip is merged into a copy."""
import hashlib, json, os, shutil, subprocess, sys, tempfile
HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ROOT = os.path.dirname(HERE)
GAME = os.path.join(ROOT, "Gaelic_Football_3d")
TEMPLATE = os.path.join(GAME, "assets", "source", "makehuman_template.glb")
PLAYER = os.path.join(GAME, "assets", "models", "gaelic_player.glb")
PARTS = os.path.join(GAME, "assets", "models", "gaelic_player.parts")
TEX = os.path.join(GAME, "assets", "textures")
sys.path.insert(0, HERE)
from sforge.gaelic_clip import CLIP_NAMES, read_glb, _anim_names, write_synthetic_clip

FORGE = os.path.join(HERE, "forge.py")


def run(*args):
    p = subprocess.run([sys.executable, FORGE, "gaelic-clip", *args], capture_output=True, text=True)
    return p.returncode, p.stdout + p.stderr


def sha(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        h.update(f.read())
    return h.hexdigest()


def main():
    assert os.path.isfile(TEMPLATE), TEMPLATE
    assert os.path.isfile(PLAYER) and os.path.isfile(PARTS)
    before = sha(PLAYER)
    code, out = run("check", PLAYER, "--parts", PARTS, "--textures", TEX)
    info = json.loads(out)
    assert code == 0 and info["ok"], out
    assert info["joints"] == 52, info["joints"]
    assert info["meshes"] == 95, info["meshes"]
    for name in CLIP_NAMES:
        assert name in info["clips"], name
    assert sha(PLAYER) == before

    tmp = tempfile.mkdtemp(prefix="gf_clip_")
    try:
        synth = os.path.join(tmp, "synth.glb")
        write_synthetic_clip(TEMPLATE, synth)
        out_dir = os.path.join(tmp, "candidate")
        code, out = run("merge", PLAYER, synth, "--source", "synth_step", "--name", "synth_step",
                        "--parts", PARTS, "--out", out_dir, "--provenance", "authored")
        assert code == 0, out
        doc, _buf = read_glb(os.path.join(out_dir, "gaelic_player.glb"))
        names = _anim_names(doc)
        for clip in CLIP_NAMES:
            assert clip in names
        assert "synth_step" in names
        assert len(doc["meshes"]) == 95
        assert len(doc["skins"][0]["joints"]) == 52
        man = json.load(open(os.path.join(out_dir, "manifest.json"), encoding="utf-8"))
        assert man["player"]["sha256"] == before
        assert man["player"]["path"] == "Gaelic_Football_3d/assets/models/gaelic_player.glb"
        assert man["clip"]["path"] is None and man["clip"]["sha256"]
        assert man["provenance"] == "authored"
        assert man["retarget_command"] is None
        assert man["retarget_command_executed"] is False
        assert "Not established" in man["rights"]
        assert man["keys"]["pelvis"]["xz_span_m"][1] < 0.1
        assert sha(PLAYER) == before
        # a second write into the same directory is refused
        code, out = run("merge", PLAYER, synth, "--source", "synth_step", "--name", "synth_step",
                        "--out", out_dir)
        assert code == 2, out
        # displacing the shipped run clip needs an explicit flag
        code, out = run("merge", PLAYER, synth, "--source", "synth_step", "--name", "run",
                        "--out", os.path.join(tmp, "nope"))
        assert code == 2 and "replace-clip" in out, out
        # the canonical model path cannot be the output
        code, out = run("merge", PLAYER, synth, "--source", "synth_step", "--name", "synth_step",
                        "--out", os.path.join(GAME, "assets", "models"))
        assert code == 2, out
        assert sha(PLAYER) == before
        # a sentence is not a retarget recipe, and an authored fixture cannot carry one
        code, out = run("merge", PLAYER, synth, "--source", "synth_step", "--name", "synth_step",
                        "--provenance", "retarget",
                        "--retarget-cmd", "synthetic fixture authored by the test, not a vendor clip",
                        "--out", os.path.join(tmp, "sentence"))
        assert code == 2 and "retarget" in out, out
        code, out = run("merge", PLAYER, synth, "--source", "synth_step", "--name", "synth_step",
                        "--provenance", "authored",
                        "--retarget-cmd", "python3 forge.py retarget clip.fbx template.glb --root-motion inplace --out one.glb",
                        "--out", os.path.join(tmp, "invented"))
        assert code == 2, out
        for fault in ("time", "quat", "pelvis"):
            bad = os.path.join(tmp, fault + ".glb")
            write_synthetic_clip(TEMPLATE, bad, fault=fault)
            code, out = run("merge", PLAYER, bad, "--source", "synth_step", "--name", "synth_step",
                            "--out", os.path.join(tmp, "bad-" + fault))
            assert code == 1, (fault, out)

        # #554 end-to-end bridge: Motion JSON (matchcapture / jointtrack / build_gaelic_moves) -> bake -> merge -> check
        motion_json = os.path.join(tmp, "mc_gaa_kick.json")
        json.dump({
            "name": "mc_gaa_kick",
            "category": "Kick",
            "loop": False,
            "duration": 0.82,
            "keys": [
                [0.0, {"hips": [8, 0, 0], "spine": [6, 0, 0], "arm_L": [24, 12, 0], "arm_R": [20, 12, 0],
                       "elbow_L": 70, "elbow_R": 70, "leg_L": [24, 3, 0], "leg_R": [-14, 3, 0], "knee_L": 35, "knee_R": 25}],
                [0.5, {"hips": [10, 0, 0], "spine": [4, -10, 0], "arm_L": [30, 22, 0], "arm_R": [-18, 16, 0],
                       "elbow_L": 35, "elbow_R": 45, "leg_L": [10, 3, 0], "leg_R": [62, 0, 0], "knee_L": 22, "knee_R": 12}],
                [1.0, {"hips": [6, 0, 0], "spine": [5, 0, 0], "arm_L": [20, 12, 0], "arm_R": [20, 12, 0],
                       "elbow_L": 65, "elbow_R": 65, "leg_L": [12, 3, 0], "leg_R": [12, 3, 0], "knee_L": 20, "knee_R": 20}],
            ],
        }, open(motion_json, "w", encoding="utf-8"))
        baked_glb = os.path.join(tmp, "mc_gaa_kick.glb")
        code, out = run("bake", motion_json, "--template", TEMPLATE, "--out", baked_glb, "--name", "mc_gaa_kick")
        assert code == 0, out
        baked_info = json.loads(out)
        assert baked_info["ok"] and baked_info["mapped_bones"] >= 14, baked_info

        merged_dir = os.path.join(tmp, "merged_from_motion")
        code, out = run("merge", PLAYER, baked_glb, "--source", "mc_gaa_kick", "--name", "mc_gaa_kick",
                        "--parts", PARTS, "--textures", TEX, "--out", merged_dir, "--provenance", "authored")
        assert code == 0, out
        merged_player = os.path.join(merged_dir, "gaelic_player.glb")
        code, out = run("check", merged_player, "--parts", os.path.join(merged_dir, "gaelic_player.parts"),
                        "--textures", TEX)
        chk = json.loads(out)
        assert code == 0 and chk["ok"], out
        assert "mc_gaa_kick" in chk["clips"] and chk["joints"] == 52 and chk["meshes"] == 95, chk
        orig_doc, _ = read_glb(PLAYER)
        assert set(_anim_names(orig_doc)).issubset(set(chk["clips"])), "lost existing player/mz clips"
        assert sum(1 for c in chk["clips"] if c.startswith("mz_")) >= 65, chk["clips"]
        # Side-on occlusion guard rejects low leg_visibility takes cleanly
        occluded = os.path.join(tmp, "occluded.json")
        json.dump({
            "name": "mc_occluded", "duration": 0.6,
            "import": {"leg_visibility": 0.18, "contact": 0.5},
            "keys": [[0.0, {"hips": [0, 0, 0]}], [1.0, {"hips": [5, 0, 0]}]],
        }, open(occluded, "w", encoding="utf-8"))
        code, out = run("bake", occluded, "--template", TEMPLATE, "--out", os.path.join(tmp, "occ.glb"))
        assert code != 0 and "occlusion" in out.lower(), out
        assert sha(PLAYER) == before
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print("gaelic clip merge: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
