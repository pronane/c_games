#!/usr/bin/env python3
"""Meshy pack ingest (#725, #829, #701, #645).

    python tools/test_meshy_ingest.py          from sprite_forge/
    python sprite_forge/tools/test_meshy_ingest.py   from the repo root

Synthetic checks do not need the Meshy pack. The shipped checks read what
`forge.py meshy ingest-pack` wrote into this tree.
"""
from __future__ import annotations

import inspect
import json
import os
import shutil
import subprocess
import sys
import tempfile

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "tools"))

from sforge import helptext, meshy_cli as MC, meshy_ingest as MI  # noqa: E402
from sforge.gui_gaelic import GaelicTab  # noqa: E402
from sforge.meshy import glb_data_uri  # noqa: E402

R = []


def check(name, ok, detail=""):
    R.append((name, bool(ok), detail))
    print("%-5s %s%s" % ("PASS" if ok else "FAIL", name, ("  " + str(detail)) if detail and not ok else ""))


def _png(path, colour, size=(8, 8), mode="RGB"):
    Image.new(mode, size, colour).save(path)


def _tiny_glb(path, length=2.0):
    """A rod of `length` along X, centred at the origin."""
    h = length / 2
    V = [[-h, 0, 0], [h, 0, 0], [h, 0.1, 0]]
    _, blob = glb_data_uri(V, [[0, 1, 2]], [[0, 0], [1, 0], [0, 1]], name="rod")
    open(path, "wb").write(blob)


# -- formula and image corrections -----------------------------------------------------------------
src = np.zeros((64, 64, 3), np.uint8)
src[:] = (0, 180, 0)
# a red block around meshy UV (0.5, 0.5). v grows downward.
src[24:40, 24:40] = (220, 0, 0)
im = Image.fromarray(src, "RGB")
off, scale, size = [0.25, 0.25], 2.0, 64
out = np.asarray(MI.remap_uv_image(im, off, scale, size, (10, 10, 10)))
# uv_atlas = uv_meshy / scale + offset. The red centre is meshy UV 0.5.
ax = int(0.5 / scale + off[0])  # 0.5
ay = int(0.5 / scale + off[1])
px, py = int(ax * size + size / 2) - size // 2, int(ay * size)
# pixel whose centre is the atlas UV
iu = int(round((0.5 / scale + off[0]) * size - 0.5))
iv = int(round((0.5 / scale + off[1]) * size - 0.5))
outside = out[2, 2]
check("UV remap puts meshy UV 0.5 at uv/scale+offset and leaves the outside as fill",
      int(out[iv, iu, 0]) > 150 and int(out[iv, iu, 1]) < 40 and list(outside) == [10, 10, 10],
      (iu, iv, out[iv, iu].tolist(), outside.tolist()))

red = Image.new("RGB", (4, 4), (200, 30, 30))
red.putpixel((0, 0), (80, 80, 80))
grey = MI.desaturate(red)
g = np.asarray(grey)
check("jersey desaturation is greyscale and keeps a light/dark difference",
      MI.channel_delta(grey) == 0 and int(g[:, :, 0].max()) != int(g[:, :, 0].min()),
      (MI.channel_delta(grey), int(g.min()), int(g.max())))

ys = np.concatenate([np.linspace(0, 1.30, 400), np.linspace(1.32, 1.48, 8), np.linspace(1.50, 1.85, 120)])
V = np.c_[np.zeros(len(ys)), ys, np.zeros(len(ys))]
cut = MI.neck_cut(V)
check("neck cut sits in the sparse band between body and head", 1.30 < cut < 1.50, cut)

# head mask on a two-triangle sheet: body at the bottom, head at the top
UV = np.array([[0.1, 0.8], [0.3, 0.8], [0.2, 0.95], [0.6, 0.2], [0.8, 0.2], [0.7, 0.4]], float)
F = np.array([[0, 1, 2], [3, 4, 5]])
Vv = np.array([[0, 1.7, 0], [0.1, 1.7, 0], [0, 1.8, 0], [0, 0.4, 0], [0.1, 0.4, 0], [0, 0.5, 0]], float)
mask, cut2, nvert, nface = MI.head_mask(UV, F, Vv, 32)
tex = np.zeros((32, 32, 3), np.uint8)
tex[:] = (20, 140, 40)
# paint the head UV (v ~ 0.8..0.95, near the bottom of a v-down image? v=0.9 -> row 0.9*32)
tex[int(0.75 * 32):, 0:int(0.4 * 32)] = (240, 20, 20)
painted = Image.fromarray(tex, "RGB")
masked = np.asarray(MI.apply_head_mask(painted, mask, (20, 140, 40)))
head_px = masked[mask]
check("skin head mask replaces painted face pixels and keeps a triangle",
      nface == 1 and nvert == 3 and head_px.size and int(head_px[:, 0].max()) < 80,
      (nface, nvert, int(mask.sum()), int(head_px[:, 0].max()) if head_px.size else None))

td = tempfile.mkdtemp(prefix="mz_scale_")
try:
    rod = os.path.join(td, "rod.glb")
    _tiny_glb(rod, 1.9)
    meta = MI.scale_glb(rod, os.path.join(td, "out.glb"), 0.9)
    from sforge.lookprops import load_glb_mesh
    ext, longest = MI.mesh_extents(load_glb_mesh(os.path.join(td, "out.glb"))[0])
    check("scale_glb makes the longest axis the target length",
          abs(meta["rescaled_longest_m"] - 0.9) < 1e-4 and abs(longest - 0.9) < 1e-3, meta)
finally:
    shutil.rmtree(td, ignore_errors=True)

try:
    MI.scan_forbidden([("shorts", "a nike logo on the hem")], ["nike", "crest"])
    refused = False
except SystemExit:
    refused = True
check("forbidden sponsor and brand words are refused", refused)
plain = {"rules": {"forbid_terms": ["nike"]}, "parts": {"jersey": {"prompt": "plain undyed cloth"}}}
check("a plain Gaelic prompt passes check_texture_prompts", MC.check_texture_prompts(plain) is True)

# -- command and Studio call the same function -----------------------------------------------------
help_txt = helptext.render("meshy")
proc = subprocess.run([sys.executable, os.path.join(HERE, "forge.py"), "meshy", "ingest-pack", "-h"],
                      capture_output=True, text=True)
gui_src = inspect.getsource(GaelicTab.ingest)
cli_src = inspect.getsource(MC.main)
check("forge.py help meshy and meshy ingest-pack -h document the command",
      "forge.py meshy ingest-pack" in help_txt and "ingest-pack" in proc.stdout and proc.returncode == 0,
      proc.stderr[-200:])
check("the Gaelic / Meshy tab and the command call ingest_pack",
      "ingest_pack(" in gui_src and "from .meshy_ingest import ingest_pack" in gui_src
      and "ingest_pack(" in cli_src and "meshy_ingest" in cli_src)

# synthetic pack: hero + hurley + one jersey map, no motions
pack = tempfile.mkdtemp(prefix="mz_pack_")
root = tempfile.mkdtemp(prefix="mz_root_")
try:
    os.makedirs(os.path.join(pack, "gaelic_hero_ref", "design_sheet"))
    os.makedirs(os.path.join(pack, "gaelic_hero_ref", "model_textures"))
    os.makedirs(os.path.join(pack, "props", "hurley", "model_textures"))
    os.makedirs(os.path.join(pack, "textures_8k", "jersey", "model_textures"))
    _tiny_glb(os.path.join(pack, "gaelic_hero_ref", "model.glb"), 1.8)
    _tiny_glb(os.path.join(pack, "props", "hurley", "model.glb"), 1.91)
    for folder, names in (
        (os.path.join(pack, "gaelic_hero_ref"), ["preview.png"]),
        (os.path.join(pack, "gaelic_hero_ref", "design_sheet"), ["view_0.png", "view_1.png", "view_2.png"]),
        (os.path.join(pack, "gaelic_hero_ref", "model_textures"), [m + ".png" for m in MI.MAPS]),
        (os.path.join(pack, "props", "hurley", "model_textures"), [m + ".png" for m in MI.MAPS]),
    ):
        for n in names:
            _png(os.path.join(folder, n), (180, 180, 180))
    jersey = np.zeros((32, 32, 3), np.uint8)
    jersey[:] = (190, 190, 190)
    jersey[8, :] = (210, 40, 40)
    Image.fromarray(jersey, "RGB").save(os.path.join(pack, "textures_8k", "jersey", "model_textures", "base_color.png"))
    for m, col in (("normal", (128, 128, 255)), ("roughness", 160), ("metallic", 0)):
        mode = "L" if m != "normal" else "RGB"
        _png(os.path.join(pack, "textures_8k", "jersey", "model_textures", m + ".png"), col, (32, 32), mode)
    for d, name in ((os.path.join(pack, "gaelic_hero_ref"), "hero"),
                    (os.path.join(pack, "props", "hurley"), "hurley"),
                    (os.path.join(pack, "textures_8k", "jersey"), "jersey")):
        json.dump({"item": name}, open(os.path.join(d, "provenance.json"), "w"))
        json.dump({"prompt": "plain"}, open(os.path.join(d, "prompts.json"), "w"))
    spec = {"version": 1, "rules": {"forbid_terms": ["nike", "crest", "sponsor"]},
            "parts": {"jersey": {"mesh": "v0_jersey", "prompt": "Plain undyed neutral cloth, no text.",
                                 "enable_original_uv": True, "enable_pbr": True, "task_id": "t-jersey"}}}
    json.dump(spec, open(os.path.join(pack, "textures_8k", "textures_gaelic.json"), "w"))
    manifest = {
        "pack": "synthetic",
        "licence": {"spdx": "LicenseRef-Owned-Meshy", "redistribution": "yes", "ml_training": "unknown",
                    "author": "Sprite Forge project owner (generated with Meshy AI, paid plan)",
                    "meshy_plan": "paid monthly plan (test)"},
        "items": [
            {"item": "gaelic_hero_ref", "category": "hero_reference", "dir": "gaelic_hero_ref", "credits": 39,
             "tasks": [{"prompt": "plain cloth, no text"}]},
            {"item": "hurley", "category": "prop", "dir": "props/hurley", "credits": 30, "issue": "#701",
             "tasks": [{"step": "preview", "prompt": "a plain ash hurley, no text"},
                       {"step": "refine", "texture_prompt": "pale wood, no markings"}]},
            {"item": "retexture_jersey", "category": "texture_8k", "dir": "textures_8k/jersey", "credits": 15,
             "tasks": [{"prompt": spec["parts"]["jersey"]["prompt"]}]},
        ],
    }
    json.dump(manifest, open(os.path.join(pack, "MANIFEST.json"), "w"))
    os.makedirs(os.path.join(root, "game_packs", "meshy"))
    report = MI.ingest_pack(pack, root=root, wire=False, log=lambda s: None)
    hurley = json.load(open(os.path.join(root, "library_owned", "src", "meshy", "props", "hurley", "provenance.json")))
    hero = json.load(open(os.path.join(root, "library_owned", "src", "meshy", "hero_ref", "gaelic", "provenance.json")))
    jprov = json.load(open(os.path.join(root, "library_owned", "src", "meshy", "textures_gaelic", "jersey", "provenance.json")))
    jimg = Image.open(os.path.join(root, "library_owned", "src", "meshy", "textures_gaelic", "jersey", "base_color.png"))
    check("synthetic ingest writes an owned hero, a 0.9 m hurley and a grey jersey",
          hero["licence"]["spdx"] == "LicenseRef-Owned-Meshy" and hero["not_an_ingame_body"] is True
          and "paid monthly plan" in hero["licence"]["meshy_plan"]
          and abs(hurley["scale"]["rescaled_longest_m"] - 0.9) < 1e-4
          and hurley["consumed_credits"] == 30
          and jprov["jersey_desaturation"]["max_channel_delta_after"] == 0
          and MI.channel_delta(jimg) == 0 and report["ok"],
          hurley["scale"])
finally:
    shutil.rmtree(pack, ignore_errors=True)
    shutil.rmtree(root, ignore_errors=True)

# -- shipped pack --------------------------------------------------------------------------------------------------
TEX = os.path.join(HERE, "library_owned", "src", "meshy", "textures_gaelic")
PROPS = os.path.join(HERE, "library_owned", "src", "meshy", "props")
HERO = os.path.join(HERE, "library_owned", "src", "meshy", "hero_ref", "gaelic")
SOCCER = os.path.join(HERE, "library_owned", "src", "meshy", "textures", "jersey", "provenance.json")
BOOT = os.path.join(HERE, "library_owned", "src", "meshy", "props", "boot", "provenance.json")
spec_path = os.path.join(HERE, "game_packs", "meshy", "textures_gaelic.json")
shipped = os.path.isfile(os.path.join(TEX, "ingest_report.json"))
check("the shipped ingest report is present", shipped, TEX)
if shipped:
    report = json.load(open(os.path.join(TEX, "ingest_report.json"), encoding="utf-8"))
    gaelic_spec = json.load(open(spec_path, encoding="utf-8"))
    check("textures_gaelic.json passes check_texture_prompts", MC.check_texture_prompts(gaelic_spec) is True)
    hero = json.load(open(os.path.join(HERO, "provenance.json"), encoding="utf-8"))
    check("hero reference is LicenseRef-Owned-Meshy, records the plan, and is not a skinned body",
          hero["licence"]["spdx"] == "LicenseRef-Owned-Meshy" and hero["not_an_ingame_body"] is True
          and hero["licence"].get("meshy_plan") and os.path.isfile(os.path.join(HERO, "model.glb"))
          and all(os.path.isfile(os.path.join(HERO, m + ".png")) for m in MI.MAPS))
    forbidden = []
    for dirpath, _, names in os.walk(os.path.join(HERE, "library_owned", "src", "meshy")):
        for n in names:
            if n != "prompts.json":
                continue
            blob = json.dumps(json.load(open(os.path.join(dirpath, n), encoding="utf-8"))).lower()
            for term in gaelic_spec["rules"]["forbid_terms"]:
                if term.lower() in blob.split():
                    forbidden.append((dirpath, term))
    check("shipped prompts do not contain a forbidden sponsor or brand term", not forbidden, forbidden)
    for name, target in (("hurley", 0.9), ("sliotar", 0.070)):
        prov = json.load(open(os.path.join(PROPS, name, "provenance.json"), encoding="utf-8"))
        from sforge.lookprops import load_glb_mesh
        _, longest = MI.mesh_extents(load_glb_mesh(os.path.join(PROPS, name, "model.glb"))[0])
        sc = prov["scale"]
        check("%s longest axis is %.3f m and provenance records both sizes" % (name, target),
              abs(longest - target) < 1e-3 and abs(sc["rescaled_longest_m"] - target) < 1e-4
              and sc["original_longest_m"] > target and prov["licence"]["spdx"] == "LicenseRef-Owned-Meshy"
              and prov["consumed_credits"] > 0,
              (longest, sc))
    jersey = np.asarray(Image.open(os.path.join(TEX, "jersey", "base_color.png")).convert("RGB"))
    jprov = json.load(open(os.path.join(TEX, "jersey", "provenance.json"), encoding="utf-8"))
    check("shipped jersey base colour is greyscale and the source delta was recorded",
          int(np.max(np.abs(jersey[:, :, 0].astype(int) - jersey[:, :, 1].astype(int)))) == 0
          and jprov["jersey_desaturation"]["max_channel_delta_after"] == 0
          and jprov["jersey_desaturation"]["max_channel_delta_before"] > 0
          and jersey.shape[0] == MI.BROADCAST
          and os.path.isfile(os.path.join(TEX, "jersey", "laptop", "base_color.png")),
          jprov["jersey_desaturation"])
    for part in ("shorts", "socks"):
        prov = json.load(open(os.path.join(TEX, part, "provenance.json"), encoding="utf-8"))
        uv = prov["uv_remap"]
        img = np.asarray(Image.open(os.path.join(TEX, part, "base_color.png")).convert("RGB"))
        fill = np.array(uv["fills"]["base_color"], np.int16)
        delta = np.abs(img.astype(np.int16) - fill).sum(-1)
        ys, xs = np.where(delta > 30)
        if len(xs) == 0:
            check("%s remap landed paint on the atlas" % part, False, "no non-fill pixels")
            continue
        u0, u1 = xs.min() / img.shape[1], xs.max() / img.shape[1]
        v0, v1 = ys.min() / img.shape[0], ys.max() / img.shape[0]
        # content must sit inside the inverse window, not stretched over the whole square
        span = 1.0 / uv["scale"]
        check("%s paint sits in the atlas window from the inverse UV formula" % part,
              u0 >= uv["offset"][0] - 0.02 and u1 <= uv["offset"][0] + span + 0.02
              and v0 >= uv["offset"][1] - 0.02 and v1 <= uv["offset"][1] + span + 0.02
              and (u1 - u0) < 0.5 and prov["licence"]["spdx"] == "LicenseRef-Owned-Meshy",
              (round(u0, 3), round(u1, 3), round(v0, 3), round(v1, 3), uv["offset"], round(span, 3)))
    skin_dir = os.path.join(TEX, "skin", "v0")
    sprov = json.load(open(os.path.join(skin_dir, "provenance.json"), encoding="utf-8"))
    smask = np.asarray(Image.open(os.path.join(skin_dir, "head_mask.png"))) > 127
    sbase = np.asarray(Image.open(os.path.join(skin_dir, "base_color.png")).convert("RGB"))
    snorm = np.asarray(Image.open(os.path.join(skin_dir, "normal.png")).convert("RGB"))
    srough = np.asarray(Image.open(os.path.join(skin_dir, "roughness.png")).convert("L"))
    if smask.shape != sbase.shape[:2]:
        smask = np.asarray(Image.open(os.path.join(skin_dir, "head_mask.png")).resize(sbase.shape[:2][::-1], Image.NEAREST)) > 127
    head_rgb = sbase[smask]
    flat = float(head_rgb.std(axis=0).max()) if head_rgb.size else 99.0
    check("skin base colour is flat on the head; normal and roughness are kept",
          sprov["skin"]["keep"] == ["normal", "roughness"] and sprov["skin"]["below_neck_only"] is True
          and flat < 1.0 and float(snorm[smask].std()) > 2.0 and float(srough[smask].std()) > 1.0,
          (round(flat, 3), round(float(snorm[smask].std()), 3), round(float(srough[smask].std()), 3)))
    bprov = json.load(open(os.path.join(TEX, "boots", "provenance.json"), encoding="utf-8"))
    check("boots export the unwrapped mesh because the atlas strip is degenerate",
          bprov["boots"]["decision"] == "unwrapped_mesh" and bprov["boots"]["original_atlas_uv_area"] < 0.01
          and bprov["boots"]["unwrapped_uv_area"] > 0.2
          and os.path.isfile(os.path.join(TEX, "boots", "unwrapped.glb")),
          bprov["boots"])
    import check_motion as CM
    for row in report["motions"]:
        clip = os.path.join(HERE, "motion_library_owned", row["clip"] + ".json")
        bvh = os.path.join(HERE, "motion_library_owned", "src", "meshy", "gaelic", row["move"] + ".bvh")
        if row["status"] != "pass":
            check("motion %s failed check_motion and was not shipped or wired" % row["move"],
                  not os.path.isfile(clip) and os.path.isfile(bvh) and row["problems"],
                  row["problems"])
            continue
        rec = json.load(open(clip, encoding="utf-8"))
        bad = [x for x in CM.check_clip(rec, row["move"]) if x[1] is False]
        full = json.load(open(os.path.join(HERE, "game_packs", "gaelic_full.json"), encoding="utf-8"))["moves"]
        core = json.load(open(os.path.join(HERE, "game_packs", "gaelic.json"), encoding="utf-8"))["moves"]
        hit = next((m for m in full if m["name"] == row["move"]), None)
        wired = bool(hit) and row["clip"] in (hit.get("prefer") or [])
        kept_core = row["move"] not in {m["name"] for m in core} and len(core) == 36
        check("motion %s passes check_motion, is owned, and is preferred by gaelic_full" % row["move"],
              not bad and rec["licence"]["spdx"] == "LicenseRef-Owned-Meshy" and wired and kept_core
              and os.path.isfile(bvh),
              (bad, wired, kept_core, len(core)))
    # existing clips and soccer maps are untouched
    old_knee = json.load(open(os.path.join(HERE, "motion_library_owned", "mz_gaelic_knee_slide.json"), encoding="utf-8"))
    soccer = json.load(open(SOCCER, encoding="utf-8"))
    boot = json.load(open(BOOT, encoding="utf-8"))
    check("existing soccer jersey, soccer boot and Gaelic knee_slide clip are unchanged",
          soccer["part"] == "jersey" and "polyester football" in soccer["prompt"]
          and boot["prop"] == "boot" and old_knee["name"] == "mz_gaelic_knee_slide"
          and "Gaelic" not in soccer["prompt"])
    def _preview(p):
        if os.path.isabs(p):
            return p
        return os.path.join(HERE, p)
    missing = [p for p in report["previews"].values() if not os.path.isfile(_preview(p))]
    check("QA previews were written", not missing, missing)

failed = [n for n, ok, _ in R if not ok]
print("\n%d passed, %d failed" % (len(R) - len(failed), len(failed)))
sys.exit(1 if failed else 0)
