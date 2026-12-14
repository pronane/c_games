#!/usr/bin/env python3
"""Arena FC graphics benchmark: how close the look is to an FC 25-class game, and whether a change
made it worse.

    python3 Tools/graphics_benchmark.py measure --shots DIR --glb Data/models/soccer_player.glb --out graphics.json
    python3 Tools/graphics_benchmark.py compare --head head.json [--base base.json] \
        [--targets Tools/graphics_targets.json] [--summary FILE] [--out result.json]

measure
  * the player model (straight from the GLB): triangles per player, skeleton joints, facial
    blend shapes, how many materials have normal / roughness maps, texture sizes, textured kits,
    number of distinct faces;
  * each shot from Tools/graphics_shots.sh (PNG + --graphics-report JSON): renderer, anti-aliasing,
    shadows, lighting features, draw calls, players' height on screen, and image measures:
    edge anti-aliasing, fine detail, dynamic range, clipping, colourfulness, grass colour.

compare
  Each metric with an 'fc' target shows the gap to an FC 25-class game.  Those targets are
  estimates of what current console football games ship (EA does not publish exact numbers), so
  they say "how far off", not "exactly where FIFA is".  A change fails if any metric gets worse
  than the base by more than its tolerance.  Exits 1 on a regression.
Needs numpy and Pillow.
"""
import argparse
import glob
import json
import math
import os
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
try:
    import gate_annotate  # noqa: E402
except ImportError:  # a checkout without it (a base side): plain-text failures, never a crash
    class gate_annotate:  # noqa: N801
        @staticmethod
        def error(gate, measure, *a, **k):
            print("GATE FAIL %s: %s %s" % (gate, measure, a))
HERE = os.path.dirname(os.path.abspath(__file__))


# --------------------------------------------------------------------------- the model (GLB)
def read_glb(path):
    b = open(path, "rb").read()
    n = struct.unpack("<I", b[12:16])[0]
    j = json.loads(b[20:20 + n])
    off = 20 + n
    binlen = struct.unpack("<I", b[off:off + 4])[0]
    return j, b[off + 8:off + 8 + binlen]


def image_size(data):
    if data[:8] == b"\x89PNG\r\n\x1a\n":
        return struct.unpack(">II", data[16:24])
    if data[:2] == b"\xff\xd8":
        i = 2
        while i < len(data) - 9:
            if data[i] != 0xFF:
                i += 1
                continue
            m = data[i + 1]
            if m in (0xC0, 0xC1, 0xC2):
                h, w = struct.unpack(">HH", data[i + 5:i + 9])
                return w, h
            seg = struct.unpack(">H", data[i + 2:i + 4])[0]
            i += 2 + seg
    return 0, 0


def audit_model(glb):
    j, binary = read_glb(glb)
    acc, bv = j["accessors"], j.get("bufferViews", [])
    ident_tris = {}
    morph = 0
    for m in j.get("meshes", []):
        name = m.get("name", "")
        mm = re.match(r"v(\d+)_", name)
        if not mm or re.search(r"lod[1-9]", name, re.I):
            continue
        tris = sum(acc[p["indices"]]["count"] // 3 for p in m["primitives"] if "indices" in p)
        ident_tris[mm.group(1)] = ident_tris.get(mm.group(1), 0) + tris
        for p in m["primitives"]:
            morph = max(morph, len(p.get("targets", [])))
    joints = max((len(s["joints"]) for s in j.get("skins", [])), default=0)
    mats = j.get("materials", [])
    player_mats = [x for x in mats if not re.search(r"lashes|brows|eye", x.get("name", ""), re.I)]
    normal = sum(1 for x in player_mats if "normalTexture" in x)
    rough = sum(1 for x in player_mats if "metallicRoughnessTexture" in x.get("pbrMetallicRoughness", {}))
    kit = [x for x in mats if re.match(r"(jersey|shorts|socks|boots|sleeves|gloves)", x.get("name", ""))]
    kit_tex = sum(1 for x in kit if "baseColorTexture" in x.get("pbrMetallicRoughness", {}))
    skin_px = []
    for im in j.get("images", []):
        if "bufferView" not in im:
            continue
        v = bv[im["bufferView"]]
        data = binary[v.get("byteOffset", 0):v.get("byteOffset", 0) + v["byteLength"]]
        w, h = image_size(data)
        if re.match(r"skin", im.get("name", ""), re.I):
            skin_px.append(max(w, h))
    tris = sorted(ident_tris.values())
    budget = budget_audit(glb, j)
    faces = max(1, len(ident_tris))
    # per face (14 Dec, #557): the desktop totals may grow as faces are added; what one face costs may not creep
    for k in ("texture_gpu_mb", "models_and_textures_mb"):
        if k in budget:
            budget[k + "_per_face"] = round(budget[k] / faces, 2)
    return dict(budget, **{
        "player_tris_lod0_median": tris[len(tris) // 2] if tris else 0,
        "skeleton_joints": joints,
        "facial_blend_shapes": morph,
        "normal_mapped_materials_pct": round(100.0 * normal / max(1, len(player_mats)), 1),
        "roughness_mapped_materials_pct": round(100.0 * rough / max(1, len(player_mats)), 1),
        "kit_textured_materials_pct": round(100.0 * kit_tex / max(1, len(kit)), 1),
        "skin_texture_px_median": sorted(skin_px)[len(skin_px) // 2] if skin_px else 0,
        "distinct_faces": len(ident_tris),
    })


def import_mode(glb, name, mime):
    """Godot's compress/mode for an image the scene importer extracted next to the GLB (None if not imported)."""
    stem = os.path.splitext(glb)[0] + "_" + name + (".jpg" if mime == "image/jpeg" else ".png")
    imp = stem + ".import"
    if not os.path.exists(imp):
        return None
    m = re.search(r"^compress/mode=(\d)", open(imp).read(), re.M)
    return int(m.group(1)) if m else None


def budget_audit(glb, j=None):
    """#557: what the player file costs - bytes by kind and estimated GPU texture memory.

    GPU memory: VRAM-compressed (Godot compress/mode 2: BC7/BC5/DXT, ASTC/ETC2) ~1 byte per pixel, otherwise
    4 bytes per pixel (RGBA8); +1/3 for mipmaps.  The game uses the imported textures only when every image has
    an import (SoccerClipRig.ImportedImages); otherwise all of them are the GLB's own, uncompressed copies."""
    if j is None:
        j, _ = read_glb(glb)
    _, binary = read_glb(glb)
    bv, acc = j.get("bufferViews", []), j.get("accessors", [])
    anim_views = set()
    for a in j.get("animations", []):
        for smp in a.get("samplers", []):
            for k in ("input", "output"):
                v = acc[smp[k]].get("bufferView")
                if v is not None:
                    anim_views.add(v)
    img_views = {im["bufferView"] for im in j.get("images", []) if "bufferView" in im}
    nbytes = lambda views: sum(bv[v]["byteLength"] for v in views)
    total = os.path.getsize(glb)
    anim_b, img_b = nbytes(anim_views), nbytes(img_views)
    modes = []
    px_total = 0
    for im in j.get("images", []):
        if "bufferView" not in im:
            continue
        v = bv[im["bufferView"]]
        w, h = image_size(binary[v.get("byteOffset", 0):v.get("byteOffset", 0) + v["byteLength"]])
        px_total += w * h
        modes.append(import_mode(glb, im.get("name", ""), im.get("mimeType", "")))
    compressed = bool(modes) and all(m == 2 for m in modes)
    per_px = 1.0 if compressed else 4.0
    mb = lambda x: round(x / 1e6, 1)
    return {
        "glb_mb": mb(total),
        "animation_mb": mb(anim_b),
        "texture_file_mb": mb(img_b),
        "mesh_and_other_mb": mb(total - anim_b - img_b),
        "models_and_textures_mb": mb(total - anim_b),
        "clips": len(j.get("animations", [])),
        "texture_gpu_mb": mb(px_total * per_px * 4 / 3),
        "textures_vram_compressed": 1.0 if compressed else 0.0,
    }


# --------------------------------------------------------------------------- the pictures
def image_metrics(png):
    import numpy as np
    from PIL import Image
    a = np.asarray(Image.open(png).convert("RGB")).astype(np.float32)
    H, W, _ = a.shape
    a = a[int(H * .06):int(H * .94), int(W * .03):int(W * .97)]   # leave out the HUD bars
    R, G, B = a[..., 0], a[..., 1], a[..., 2]
    lum = .299 * R + .587 * G + .114 * B
    # fine detail: variance of the Laplacian - of the image with single-pixel speckle taken out (a 3x3
    # median).  On the raw image, shimmer and speckle (a sparkling pore tile, dithered alpha) scored as
    # "detail": removing them read as a loss (#547).  The raw figure and the speckle itself are reported too.
    lap = lambda x: (-4 * x[1:-1, 1:-1] + x[:-2, 1:-1] + x[2:, 1:-1] + x[1:-1, :-2] + x[1:-1, 2:])
    shifts = [lum[1 + dy:lum.shape[0] - 1 + dy, 1 + dx:lum.shape[1] - 1 + dx] for dy in (-1, 0, 1) for dx in (-1, 0, 1)]
    med = np.median(np.stack(shifts), axis=0)
    detail_raw = float(lap(lum).var())
    detail = float(lap(med).var())
    # speckle: share of pixels more than 18 levels off their 3x3 median (isolated bright / dark dots)
    speckle = float((np.abs(lum[1:-1, 1:-1] - med) > 18).mean())
    # anti-aliasing: on strong edges, how often the edge pixel sits between its neighbours'
    # extremes (smoothed) rather than at one of them (a hard staircase)
    gx = np.abs(lum[1:-1, 2:] - lum[1:-1, :-2]); gy = np.abs(lum[2:, 1:-1] - lum[:-2, 1:-1])
    edge = np.maximum(gx, gy) > 60
    nb = np.stack([lum[:-2, 1:-1], lum[2:, 1:-1], lum[1:-1, :-2], lum[1:-1, 2:]])
    lo, hi = nb.min(0), nb.max(0)
    c = lum[1:-1, 1:-1]
    span = np.maximum(hi - lo, 1)
    mid = ((c - lo) / span > .15) & ((hi - c) / span > .15)
    aa = float(mid[edge].mean()) if edge.any() else 0.0
    p1, p99 = np.percentile(lum, [1, 99])
    clipped = float(((lum > 250) | (lum < 4)).mean())
    rg, yb = R - G, .5 * (R + G) - B
    colourful = float(np.sqrt(rg.std() ** 2 + yb.std() ** 2) + .3 * np.sqrt(rg.mean() ** 2 + yb.mean() ** 2))
    grass = (G > R + 12) & (G > B + 12)
    out = dict(detail=round(detail, 2), detail_raw=round(detail_raw, 2), speckle_pct=round(speckle * 100, 3),
               aa_edge_smoothness=round(aa, 4), dynamic_range=round(float(p99 - p1), 1),
               clipped_pct=round(clipped * 100, 3), colourfulness=round(colourful, 2), grass_pct=round(float(grass.mean()) * 100, 1))
    if grass.sum() > 1000:
        mx, mn = a.max(-1), a.min(-1)
        sat = np.where(mx > 0, (mx - mn) / np.maximum(mx, 1), 0)
        out["grass_saturation"] = round(float(sat[grass].mean()), 3)
        out["grass_brightness"] = round(float(lum[grass].mean()), 1)
    return out


def restamp(a):
    """Re-measure the image metrics of an existing graphics.json from its shots' PNGs, with this tool, so a
    base measured by an older tool is compared like for like (the model audit is left as it was)."""
    res = json.load(open(a.graphics))
    d = os.path.dirname(os.path.abspath(a.graphics))
    for name, shot in (res.get("shots") or {}).items():
        png = os.path.join(d, name + ".png")
        if os.path.exists(png):
            shot["image"] = image_metrics(png)
    json.dump(res, open(a.graphics, "w"), indent=1)
    return 0


def measure(a):
    res = {"model": audit_model(a.glb), "shots": {}}
    web = os.path.splitext(a.glb)[0] + "_web.glb"
    if os.path.exists(web):
        res["model_web"] = budget_audit(web)
    # the clips are their own file, shared by every player model (#557): its animation bytes are the budget
    clips = os.path.join(os.path.dirname(a.glb), "soccer_clips.glb")
    if os.path.exists(clips):
        res["clips"] = budget_audit(clips)
    for png in sorted(glob.glob(os.path.join(a.shots, "*.png"))):
        name = os.path.splitext(os.path.basename(png))[0]
        rep = os.path.join(a.shots, name + ".json")
        shot = {"image": image_metrics(png)}
        if os.path.exists(rep):
            shot["render"] = json.load(open(rep))
        res["shots"][name] = shot
    json.dump(res, open(a.out, "w"), indent=1)
    print(json.dumps(res, indent=1))
    return 0


# --------------------------------------------------------------------------- compare
def lookup(d, dotted):
    for k in dotted.split("."):
        if not isinstance(d, dict) or k not in d:
            return None
        d = d[k]
    if isinstance(d, bool):
        return 1.0 if d else 0.0
    return d


def compare(a):
    T = json.load(open(a.targets))
    head = json.load(open(a.head))
    base = json.load(open(a.base)) if a.base and os.path.exists(a.base) else None
    fails, rows = [], []
    renderer = lookup(head, "shots.broadcast.render.renderer") or "?"
    lines = ["## Graphics benchmark: %s", "",
             "Shots rendered with **%s** on the CI runner (no GPU: this is the web/mobile renderer; the desktop "
             "Forward+ look needs a GPU run). FC targets are estimates of an FC 25-class game." % renderer, ""]
    # Image metrics and draw calls depend on what is in frame: when a shot's camera moved
    # (a deliberate framing change), they are reported but not compared.
    reframed = set()
    if base:
        for shot in (head.get("shots") or {}):
            hr = lookup(head, "shots.%s.render" % shot) or {}
            br = lookup(base, "shots.%s.render" % shot) or {}
            if "camera_pos" in hr and "camera_pos" in br:
                dp = math.dist(hr["camera_pos"], br["camera_pos"])
                nh, nb = math.hypot(*hr["camera_fwd"]) or 1.0, math.hypot(*br["camera_fwd"]) or 1.0
                dot = sum(x * y for x, y in zip(hr["camera_fwd"], br["camera_fwd"])) / (nh * nb)
                ang = math.degrees(math.acos(max(-1.0, min(1.0, dot))))
                if dp > .5 or ang > 2 or abs(hr["camera_fov"] - br["camera_fov"]) > 1:
                    reframed.add(shot)
    if reframed:
        lines += ["Camera framing changed in: **%s** (moved or re-aimed). Their image metrics and draw calls "
                  "are shown but not compared with the base." % ", ".join(sorted(reframed)), ""]
    for section, metrics in T["metrics"].items():
        lines += ["### " + section, "", "| | measure | FC-class target | base | this change | gap |", "|---|---|---|---|---|---|"]
        for key, rule in metrics.items():
            h = lookup(head, key)
            if h is None:
                continue
            b = lookup(base, key) if base else None
            parts = key.split(".")
            framing_dependent = len(parts) > 3 and parts[0] == "shots" and parts[1] in reframed and (
                parts[2] == "image" or parts[3] == "draw_calls_in_frame")
            higher = rule.get("higher_is_better", True)
            tol = rule.get("tolerance", 0)
            tolr = rule.get("tolerance_pct", 0) / 100.0
            worse = False
            # compare_base false: a capacity budget (grows with content, e.g. more faces) - only its max fails
            if b is not None and not framing_dependent and rule.get("compare_base", True):
                allow = max(tol, abs(b) * tolr)
                worse = (h < b - allow) if higher else (h > b + allow)
            over = ("max" in rule and h > rule["max"]) or ("min" in rule and h < rule["min"])
            if over:
                fails.append(rule.get("label", key) + " (budget)")
                gate_annotate.error("graphics benchmark", rule.get("label", key) + " budget", h, b,
                                    "budget %s" % ("<= %g" % rule["max"] if "max" in rule else ">= %g" % rule["min"]), key)
                worse = True
            if worse and not over:
                fails.append(rule.get("label", key))
                gate_annotate.error("graphics benchmark", rule.get("label", key), h, b,
                                    "%s by at most %g" % ("drop" if higher else "rise", allow), key)
            fc = rule.get("fc")
            if fc is None and ("max" in rule or "min" in rule):
                fc = rule.get("max", rule.get("min"))
                higher = "min" in rule
            if fc is None:
                gap, status = "", ("❌" if worse else "✅")
            else:
                met = h >= fc if higher else h <= fc
                gap = "meets" if met else ("%.0f%% of target" % (100.0 * h / fc) if higher and fc else "above target")
                status = "❌" if worse else ("✅" if met else "🟡")
            fmt = lambda v: "n/a" if v is None else ("%g" % round(v, 3))
            lines.append("| %s | %s | %s | %s | %s | %s |" % (status, rule.get("label", key),
                                                              "" if fc is None else ("%s%g" % ("≥ " if higher else "≤ ", fc)),
                                                              fmt(b), fmt(h), gap))
            rows.append(dict(key=key, base=b, head=h, fc=fc, worse=worse))
        lines.append("")
    lines[0] = lines[0] % ("no regressions" if not fails else "%d regression(s): %s" % (len(fails), ", ".join(fails)))
    lines += ["🟡 = short of an FC 25-class game but no worse than the base. ❌ = worse than the base."]
    text = "\n".join(lines) + "\n"
    print(text)
    if a.summary:
        open(a.summary, "a").write(text)
    if a.out:
        json.dump(dict(passed=not fails, fails=fails, rows=rows), open(a.out, "w"), indent=1)
    return 1 if fails else 0


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    m = sub.add_parser("measure")
    m.add_argument("--shots", required=True)
    m.add_argument("--glb", required=True)
    m.add_argument("--out", required=True)
    r = sub.add_parser("restamp", help="re-measure a graphics.json's image metrics from its PNGs")
    r.add_argument("--graphics", required=True)
    c = sub.add_parser("compare")
    c.add_argument("--head", required=True)
    c.add_argument("--base")
    c.add_argument("--targets", default=os.path.join(HERE, "graphics_targets.json"))
    c.add_argument("--summary")
    c.add_argument("--out")
    a = ap.parse_args(argv)
    return measure(a) if a.cmd == "measure" else restamp(a) if a.cmd == "restamp" else compare(a)


if __name__ == "__main__":
    sys.exit(main())
