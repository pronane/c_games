"""Install an unpacked Meshy pack with Sprite Forge (`forge.py meshy ingest-pack`).

The Studio Gaelic / Meshy tab calls `ingest_pack` — the same function as the command.
Nothing here spends Meshy credits. It copies and corrects files the pack already holds:

  hero reference     library_owned/src/meshy/hero_ref/gaelic/
                     (a detail-bake source, not an in-game skinned body)
  rigid props        library_owned/src/meshy/props/<name>/
                     hurley rescaled to 0.9 m, sliotar to 70 mm
  Gaelic textures    library_owned/src/meshy/textures_gaelic/
                     broadcast 4096 and laptop 2048; soccer textures are not touched
  motions            motion_library_owned/src/meshy/gaelic/*.bvh
                     imported as mz_gaelic_<move> when check_motion passes

Shorts and socks come back with UVs that were scaled up for Meshy. The inverse
`uv_atlas = uv_meshy / scale + offset` puts the paint on the Gaelic atlas.
The jersey base colour is desaturated so a county tint has no red line.
Skin keeps normal and roughness, and the head of the base colour is replaced
so painted face features are not used (#725, below the neck).
Boot atlas UVs are a degenerate strip, so the unwrapped mesh is the boot part.
"""
from __future__ import annotations

import hashlib
import json
import os
import shutil

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

BROADCAST = 4096
LAPTOP = 2048
PROP_TARGETS = {"hurley": 0.90, "sliotar": 0.070}
MAPS = ("base_color", "normal", "roughness", "metallic")
PASSING_MOVES = ("rise_from_slide", "shoulder_barge")
MOVE_META = {
    "rise_from_slide": {"library": "get_up", "category": "Contact", "duration": 3.0},
    "shoulder_barge": {"library": "walk", "category": "Contact", "duration": 2.5},
    "knee_slide_catch": {"library": "dive", "category": "Ball", "duration": 3.0},
}

Image.MAX_IMAGE_PIXELS = None


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def _dump(path, data):
    """Rewrite JSON. Game packs end with a newline; the Meshy prompt files do not."""
    nl = True
    if os.path.isfile(path):
        nl = open(path, "rb").read().endswith(b"\n")
    text = json.dumps(data, indent=1) + ("\n" if nl else "")
    with open(path, "w", encoding="utf-8") as f:
        f.write(text)


def licence_block(manifest_lic, source_url, notes):
    return {
        "spdx": "LicenseRef-Owned-Meshy",
        "author": manifest_lic.get("author") or "Sprite Forge project owner (generated with Meshy AI, paid plan)",
        "source_url": source_url,
        "redistribution": "yes",
        "ml_training": manifest_lic.get("ml_training", "unknown"),
        "meshy_plan": manifest_lic.get("meshy_plan", ""),
        "notes": notes,
    }


def require_owned(manifest):
    lic = manifest.get("licence") or {}
    if lic.get("spdx") != "LicenseRef-Owned-Meshy" or lic.get("redistribution") != "yes":
        raise SystemExit("pack licence must be LicenseRef-Owned-Meshy with redistribution yes")
    if not lic.get("meshy_plan"):
        raise SystemExit("pack licence has no Meshy plan recorded")
    return lic


def scan_forbidden(texts, terms):
    """Word-boundary search. `texts` is a list of (label, string)."""
    import re
    bad = []
    for label, text in texts:
        low = (text or "").lower()
        for t in terms:
            if re.search(r"\b%s\b" % re.escape(t.lower()), low):
                bad.append("%s: forbidden term %r" % (label, t))
    if bad:
        raise SystemExit("pack prompts refused:\n  " + "\n  ".join(bad))


def mesh_extents(V):
    ext = np.asarray(V, float).max(0) - np.asarray(V, float).min(0)
    return [float(x) for x in ext], float(np.max(ext))


def uv_area(UV, F):
    a, b, c = UV[F[:, 0]], UV[F[:, 1]], UV[F[:, 2]]
    return float(0.5 * np.abs((b[:, 0] - a[:, 0]) * (c[:, 1] - a[:, 1]) - (b[:, 1] - a[:, 1]) * (c[:, 0] - a[:, 0])).sum())


def _vec3(doc, buf, index):
    a = doc["accessors"][index]
    if a.get("componentType") != 5126 or a.get("type") != "VEC3":
        raise SystemExit("POSITION accessor %s is not float3" % index)
    bv = doc["bufferViews"][a["bufferView"]]
    off = bv.get("byteOffset", 0) + a.get("byteOffset", 0)
    stride = bv.get("byteStride") or 12
    n = a["count"]
    raw = np.frombuffer(buf, np.uint8)
    if stride == 12:
        arr = np.frombuffer(raw, np.float32, count=n * 3, offset=off).reshape(n, 3).copy()
    else:
        arr = np.empty((n, 3), np.float32)
        for i in range(n):
            arr[i] = np.frombuffer(raw, np.float32, count=3, offset=off + i * stride)
    return arr, off, stride


def _write_vec3(buf, arr, off, stride):
    arr = np.ascontiguousarray(arr, np.float32)
    if stride == 12:
        buf[off:off + arr.size * 4] = arr.tobytes()
        return
    for i in range(len(arr)):
        buf[off + i * stride:off + i * stride + 12] = arr[i].tobytes()


def scale_glb(src, dst, target_m):
    """Uniform-scale a static GLB so its longest axis is `target_m` metres, recentred at the origin.

    Embedded images stay. Returns original and rescaled extents.
    """
    from .gaelic_clip import read_glb, write_glb
    doc, buf = read_glb(src)
    accs = []
    for mesh in doc.get("meshes", []):
        for prim in mesh.get("primitives", []):
            if "POSITION" in prim.get("attributes", {}):
                accs.append(prim["attributes"]["POSITION"])
    if not accs:
        raise SystemExit("%s has no POSITION accessor" % src)
    arrays = []
    for i in accs:
        arr, off, stride = _vec3(doc, buf, i)
        arrays.append((i, arr, off, stride))
    stacked = np.concatenate([a for _, a, _, _ in arrays], 0)
    ext, longest = mesh_extents(stacked)
    if longest <= 1e-8:
        raise SystemExit("%s has no size" % src)
    centre = (stacked.min(0) + stacked.max(0)) * 0.5
    factor = float(target_m) / longest
    scaled = []
    for i, arr, off, stride in arrays:
        out = (arr - centre) * factor
        _write_vec3(buf, out, off, stride)
        doc["accessors"][i]["min"] = [float(x) for x in out.min(0)]
        doc["accessors"][i]["max"] = [float(x) for x in out.max(0)]
        scaled.append(out)
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    write_glb(dst, doc, buf)
    new_ext, new_long = mesh_extents(np.concatenate(scaled, 0))
    return {
        "original_extents_m": [round(x, 6) for x in ext],
        "original_longest_m": round(longest, 6),
        "centre_m": [round(float(x), 6) for x in centre],
        "target_m": float(target_m),
        "factor": round(factor, 6),
        "rescaled_extents_m": [round(x, 6) for x in new_ext],
        "rescaled_longest_m": round(new_long, 6),
    }


def desaturate(im):
    """Base colour -> greyscale detail. A thin red line becomes the same grey as the cloth around it."""
    a = np.asarray(im.convert("RGB"), np.float32)
    lum = a @ np.array([0.2126, 0.7152, 0.0722], np.float32)
    g = np.clip(lum + 0.5, 0, 255).astype(np.uint8)
    return Image.fromarray(np.stack([g, g, g], -1), "RGB")


def channel_delta(im):
    a = np.asarray(im.convert("RGB"), np.int16)
    return int(max(np.max(np.abs(a[:, :, 0] - a[:, :, 1])), np.max(np.abs(a[:, :, 1] - a[:, :, 2]))))


def remap_uv_image(im, offset, scale, size, fill):
    """Sample a Meshy UV texture onto atlas UVs.

    The pack's formula is `uv_meshy = (uv_atlas - offset) * scale`,
    so `uv_atlas = uv_meshy / scale + offset`. Image v grows downward,
    the same way as the kit atlas.
    """
    src = np.asarray(im)
    if src.ndim == 2:
        src = src[:, :, None]
        flat = True
    else:
        flat = False
    h, w = src.shape[:2]
    off = np.asarray(offset, np.float64)
    sc = float(scale)
    out = np.empty((size, size, src.shape[2]), np.uint8)
    fill_a = np.array(fill, np.float32).reshape(1, 1, -1)
    if fill_a.shape[2] == 1 and src.shape[2] == 3:
        fill_a = np.repeat(fill_a, 3, 2)
    if fill_a.shape[2] != src.shape[2]:
        fill_a = np.full((1, 1, src.shape[2]), float(fill if np.ndim(fill) == 0 else fill[0]), np.float32)
    xs = (np.arange(size) + 0.5) / size
    for y0 in range(0, size, 256):
        y1 = min(size, y0 + 256)
        v = ((np.arange(y0, y1) + 0.5) / size)[:, None]
        u = xs[None, :]
        mu = (u - off[0]) * sc
        mv = (v - off[1]) * sc
        valid = (mu >= 0.0) & (mu <= 1.0) & (mv >= 0.0) & (mv <= 1.0)
        x = np.clip(mu, 0, 1) * (w - 1)
        y = np.clip(mv, 0, 1) * (h - 1)
        x0 = np.floor(x).astype(np.int32)
        y0i = np.floor(y).astype(np.int32)
        x1 = np.clip(x0 + 1, 0, w - 1)
        y1i = np.clip(y0i + 1, 0, h - 1)
        x0 = np.clip(x0, 0, w - 1)
        y0i = np.clip(y0i, 0, h - 1)
        wx = (x - x0)[..., None].astype(np.float32)
        wy = (y - y0i)[..., None].astype(np.float32)
        a = src[y0i, x0].astype(np.float32)
        b = src[y0i, x1].astype(np.float32)
        c = src[y1i, x0].astype(np.float32)
        d = src[y1i, x1].astype(np.float32)
        samp = a * (1 - wx) * (1 - wy) + b * wx * (1 - wy) + c * (1 - wx) * wy + d * wx * wy
        samp = np.where(valid[..., None], samp, fill_a)
        out[y0:y1] = np.clip(samp + 0.5, 0, 255).astype(np.uint8)
    if flat:
        return Image.fromarray(out[:, :, 0], "L")
    mode = "RGBA" if out.shape[2] == 4 else "RGB"
    return Image.fromarray(out, mode)


def neck_cut(V):
    """Height of the narrowest horizontal slab in the upper body: the neck.

    Vertices at or above this height are the head. On the Gaelic v0 body that
    slab sits at the base of the head, so painted face features fall inside it.
    """
    y = np.asarray(V, float)[:, 1]
    y0, y1 = float(y.min()), float(y.max())
    span = max(y1 - y0, 1e-6)
    hs = np.linspace(y0 + 0.62 * span, y0 + 0.90 * span, 48)
    thick = 0.018 * span
    counts = np.array([np.count_nonzero(np.abs(y - h) <= thick) for h in hs])
    return float(hs[int(np.argmin(counts))])


def head_mask(UV, F, V, size, cut=None):
    """UV mask (bool array, row 0 at the top) of triangles at or above the neck."""
    from .lookmaps import raster
    cut = neck_cut(V) if cut is None else float(cut)
    head_v = V[:, 1] >= cut
    faces = F[head_v[F].sum(1) >= 2]
    if len(faces) == 0:
        raise SystemExit("head mask is empty (neck cut %.3f)" % cut)
    small = min(size, 1024)
    uvp = np.c_[UV[:, 0] * small, UV[:, 1] * small]
    m, _ = raster(uvp, faces, (small, small))
    im = Image.fromarray(m.astype(np.uint8) * 255, "L")
    rad = max(3, int(round(6 * small / 1024)))
    if rad % 2 == 0:
        rad += 1
    im = im.filter(ImageFilter.MaxFilter(rad))
    if small != size:
        im = im.resize((size, size), Image.NEAREST)
    return np.asarray(im) > 127, cut, int(head_v.sum()), int(len(faces))


def apply_head_mask(im, mask, fill):
    """Replace masked pixels. `fill` is a colour tuple or a scalar."""
    a = np.asarray(im)
    out = a.copy()
    if out.ndim == 2:
        out[mask] = int(fill if np.ndim(fill) == 0 else fill[0])
        return Image.fromarray(out, "L")
    col = np.array(fill, np.uint8)
    if col.shape[0] != out.shape[2]:
        col = np.repeat(col[:1], out.shape[2])
    out[mask] = col
    return Image.fromarray(out, "RGB" if out.shape[2] == 3 else "RGBA")


def _open_map(path, kind):
    im = Image.open(path)
    if kind in ("roughness", "metallic"):
        return im.convert("L")
    return im.convert("RGB")


def _fill_for(kind):
    return {"base_color": (210, 210, 210), "normal": (128, 128, 255), "roughness": 170, "metallic": 0}[kind]


def _save_tiers(im, directory, name):
    os.makedirs(directory, exist_ok=True)
    os.makedirs(os.path.join(directory, "laptop"), exist_ok=True)
    bro = im if im.size == (BROADCAST, BROADCAST) else im.resize((BROADCAST, BROADCAST), Image.LANCZOS)
    lap = bro.resize((LAPTOP, LAPTOP), Image.LANCZOS)
    bro.save(os.path.join(directory, name), optimize=True)
    lap.save(os.path.join(directory, "laptop", name), optimize=True)
    return bro


def _item_map(manifest):
    return {it["item"]: it for it in manifest["items"]}


def _sha_of(item, suffix):
    for f in item.get("files") or []:
        if isinstance(f, str):
            if f.endswith(suffix):
                return None
        elif f.get("path", "").endswith(suffix):
            return f.get("sha256")
    return None


def _verify(path, expect, log):
    got = sha256_file(path)
    if expect and got != expect:
        raise SystemExit("%s sha256 %s does not match the manifest %s" % (path, got, expect))
    return got


def _roots(root):
    root = os.path.abspath(root or HERE)
    return {
        "root": root,
        "hero": os.path.join(root, "library_owned", "src", "meshy", "hero_ref", "gaelic"),
        "props": os.path.join(root, "library_owned", "src", "meshy", "props"),
        "tex": os.path.join(root, "library_owned", "src", "meshy", "textures_gaelic"),
        "motion_src": os.path.join(root, "motion_library_owned", "src", "meshy", "gaelic"),
        "motion_lib": os.path.join(root, "motion_library_owned"),
        "prompts": os.path.join(root, "game_packs", "meshy"),
        "packs": os.path.join(root, "game_packs"),
    }


def _copy_checked(src, dst, expect):
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    shutil.copyfile(src, dst)
    got = sha256_file(dst)
    if expect and got != expect:
        raise SystemExit("copied %s sha256 drifted" % dst)
    return got


def ingest_hero(pack, item, lic, dest, log):
    os.makedirs(dest, exist_ok=True)
    src = os.path.join(pack, "gaelic_hero_ref")
    copied = {}
    for name in ("model.glb", "preview.png", "prompts.json"):
        copied[name] = _copy_checked(os.path.join(src, name), os.path.join(dest, name), _sha_of(item, "/" + name))
    sheet = os.path.join(dest, "design_sheet")
    os.makedirs(sheet, exist_ok=True)
    for i in range(3):
        fn = "view_%d.png" % i
        copied["design_sheet/" + fn] = _copy_checked(os.path.join(src, "design_sheet", fn), os.path.join(sheet, fn),
                                                     _sha_of(item, "design_sheet/" + fn))
    tex = os.path.join(src, "model_textures")
    for m in MAPS:
        fn = m + ".png"
        copied[fn] = _copy_checked(os.path.join(tex, fn), os.path.join(dest, fn), _sha_of(item, "model_textures/" + fn))
    source = json.load(open(os.path.join(src, "provenance.json"), encoding="utf-8"))
    prov = {
        "role": "hero_reference",
        "not_an_ingame_body": True,
        "issue": "#725",
        "item": "gaelic_hero_ref",
        "consumed_credits": item.get("credits"),
        "files": copied,
        "source_files_not_shipped": {"model.fbx": _sha_of(item, "model.fbx")},
        "source_provenance_sha256": sha256_file(os.path.join(src, "provenance.json")),
        "licence": licence_block(lic, "https://www.meshy.ai (Image to 3D)",
                                 "Hero reference and detail bake source for the Gaelic kit (#725). "
                                 "Not an in-game skinned body: bodies, skeleton and skin weights stay Sprite Forge. "
                                 + (lic.get("meshy_plan") or "")),
        "meshy_plan": lic.get("meshy_plan"),
        "source": source,
    }
    with open(os.path.join(dest, "provenance.json"), "w", encoding="utf-8") as f:
        json.dump(prov, f, indent=1)
        f.write("\n")
    log("hero reference -> %s (not an in-game body)" % dest)
    return {"dir": dest, "credits": item.get("credits")}


def ingest_prop(pack, item, lic, props_root, log):
    name = item["item"]
    src = os.path.join(pack, item["dir"])
    dest = os.path.join(props_root, name)
    os.makedirs(dest, exist_ok=True)
    model_src = os.path.join(src, "model.glb")
    _verify(model_src, _sha_of(item, "model.glb"), log)
    scale = None
    if name in PROP_TARGETS:
        scale = scale_glb(model_src, os.path.join(dest, "model.glb"), PROP_TARGETS[name])
        log("prop %s scaled %.4f m -> %.4f m (factor %.4f)" % (
            name, scale["original_longest_m"], scale["rescaled_longest_m"], scale["factor"]))
    else:
        _copy_checked(model_src, os.path.join(dest, "model.glb"), _sha_of(item, "model.glb"))
    files = {"model": "model.glb"}
    tex = os.path.join(src, "model_textures")
    for m in MAPS:
        fn = m + ".png"
        files[m] = fn
        _copy_checked(os.path.join(tex, fn), os.path.join(dest, fn), _sha_of(item, "model_textures/" + fn))
    if os.path.isfile(os.path.join(src, "preview.png")):
        _copy_checked(os.path.join(src, "preview.png"), os.path.join(dest, "preview.png"), _sha_of(item, "preview.png"))
    shutil.copyfile(os.path.join(src, "prompts.json"), os.path.join(dest, "prompts.json"))
    source = json.load(open(os.path.join(src, "provenance.json"), encoding="utf-8"))
    prov = {
        "prop": name,
        "issue": item.get("issue"),
        "binds_to": item.get("binds_to"),
        "task_id": next((t.get("task_id") for t in item.get("tasks", []) if t.get("step") == "refine"), None),
        "consumed_credits": item.get("credits"),
        "prompt": next((t.get("prompt") for t in item.get("tasks", []) if t.get("prompt")), ""),
        "texture_prompt": next((t.get("texture_prompt") for t in item.get("tasks", []) if t.get("texture_prompt")), ""),
        "files": files,
        "scale": scale,
        "source_provenance_sha256": sha256_file(os.path.join(src, "provenance.json")),
        "licence": licence_block(lic, "https://www.meshy.ai (Text to 3D)",
                                 "Generated with Meshy Text to 3D on the owner's paid plan; the owner holds the rights "
                                 "and allows it in this project's repo and builds."),
        "source": source,
    }
    with open(os.path.join(dest, "provenance.json"), "w", encoding="utf-8") as f:
        json.dump(prov, f, indent=1)
        f.write("\n")
    log("prop %s -> %s" % (name, dest))
    return {"dir": dest, "scale": scale, "credits": item.get("credits")}


def _body_for_skin(pack):
    from .lookprops import load_glb_mesh
    path = os.path.join(pack, "textures_8k", "_input_parts", "skin.glb")
    if not os.path.isfile(path):
        raise SystemExit("skin head mask needs textures_8k/_input_parts/skin.glb (the Gaelic body, original UVs)")
    V, N, UV, F = load_glb_mesh(path)
    return V, UV, F


def ingest_textures(pack, manifest, lic, tex_root, prompt_dst, log):
    from .meshy_cli import check_texture_prompts
    spec_path = os.path.join(pack, "textures_8k", "textures_gaelic.json")
    spec = json.load(open(spec_path, encoding="utf-8"))
    check_texture_prompts(spec)
    os.makedirs(os.path.dirname(prompt_dst), exist_ok=True)
    shutil.copyfile(spec_path, prompt_dst)
    items = _item_map(manifest)
    V = UV = F = None
    mask = cut = None
    report = {}
    previews = {}
    for part in spec["parts"]:
        key = "retexture_" + part
        if key not in items:
            raise SystemExit("manifest has no %s for textures_gaelic.json part %s" % (key, part))
        item = items[key]
        sp = spec["parts"][part]
        src = os.path.join(pack, "textures_8k", part, "model_textures")
        if part == "skin":
            dest = os.path.join(tex_root, "skin", "v0")
        else:
            dest = os.path.join(tex_root, part)
        os.makedirs(dest, exist_ok=True)
        info = {"part": part, "maps": {}, "source_sha256": {}}
        uv = sp.get("uv_normalize")
        if part == "boots":
            from .lookprops import load_glb_mesh
            from .meshy import glb_data_uri
            raw = os.path.join(pack, "textures_8k", "boots", "model.glb")
            inp = os.path.join(pack, "textures_8k", "_input_parts", "boots.glb")
            Vb, Nb, UVb, Fb = load_glb_mesh(raw)
            _, blob = glb_data_uri(Vb, Fb, UVb, Nb, name="gaelic_boots_unwrapped")
            with open(os.path.join(dest, "unwrapped.glb"), "wb") as f:
                f.write(blob)
            orig_area = None
            if os.path.isfile(inp):
                Vi, _, UVi, Fi = load_glb_mesh(inp)
                orig_area = uv_area(UVi, Fi)
            info["boots"] = {
                "decision": "unwrapped_mesh",
                "original_atlas_uv_area": orig_area,
                "unwrapped_uv_area": uv_area(UVb, Fb),
                "note": "Original atlas UVs are a degenerate strip, so Meshy unwrapped the boots "
                        "(enable_original_uv false). Painting that back onto the strip cannot hold a boot. "
                        "unwrapped.glb carries the new UVs; the maps are in that UV space.",
            }
            log("boots: atlas UV area %s, unwrapped UV area %.3f -> unwrapped.glb" % (
                ("%.4f" % orig_area) if orig_area is not None else "?", info["boots"]["unwrapped_uv_area"]))
        if part == "skin":
            V, UV, F = _body_for_skin(pack)
            mask, cut, nvert, nface = head_mask(UV, F, V, BROADCAST)
            info["skin"] = {"below_neck_only": True, "keep": ["normal", "roughness"],
                            "neck_cut_y": round(cut, 4), "head_vertices": nvert, "head_triangles": nface,
                            "masked_maps": ["base_color", "metallic"]}
            Image.fromarray(mask.astype(np.uint8) * 255, "L").save(os.path.join(dest, "head_mask.png"), optimize=True)
            log("skin: neck cut y=%.3f, %d head vertices masked on base_color and metallic" % (cut, nvert))
        for m in MAPS:
            path = os.path.join(src, m + ".png")
            expect = _sha_of(item, "model_textures/" + m + ".png")
            info["source_sha256"][m] = _verify(path, expect, log)
            im = _open_map(path, m)
            if part == "jersey" and m == "base_color":
                before = channel_delta(im)
                thumb = im.copy()
                thumb.thumbnail((640, 640))
                previews["jersey_before"] = thumb
                im = desaturate(im)
                after = channel_delta(im)
                info["jersey_desaturation"] = {"max_channel_delta_before": before, "max_channel_delta_after": after}
                log("jersey base_color desaturated (channel delta %d -> %d)" % (before, after))
            if uv and part in ("shorts", "socks"):
                im = remap_uv_image(im, uv["offset"], uv["scale"], BROADCAST, _fill_for(m))
                info["uv_remap"] = {"formula": uv["formula"], "offset": uv["offset"], "scale": uv["scale"],
                                    "fills": {k: _fill_for(k) for k in MAPS}}
            if part == "skin" and m in ("base_color", "metallic"):
                if im.size != (BROADCAST, BROADCAST):
                    im = im.resize((BROADCAST, BROADCAST), Image.LANCZOS)
                if m == "base_color":
                    below = UV[V[:, 1] < cut]
                    if len(below):
                        xs = np.clip((below[:, 0] * (BROADCAST - 1)).astype(int), 0, BROADCAST - 1)
                        ys = np.clip((below[:, 1] * (BROADCAST - 1)).astype(int), 0, BROADCAST - 1)
                        cols = np.asarray(im.convert("RGB"))[ys, xs]
                        fill = tuple(int(x) for x in np.median(cols, 0))
                    else:
                        fill = (180, 150, 130)
                    info["skin"]["base_fill"] = list(fill)
                else:
                    fill = 0
                im = apply_head_mask(im, mask, fill)
            saved = _save_tiers(im, dest, m + ".png")
            info["maps"][m] = m + ".png"
            if m == "base_color":
                thumb = saved.copy()
                thumb.thumbnail((480, 480))
                previews[part] = thumb
            log("  %s/%s %s -> %d and %d" % (part, m, im.size, BROADCAST, LAPTOP))
        source = json.load(open(os.path.join(pack, "textures_8k", part, "provenance.json"), encoding="utf-8"))
        prov = {
            "part": part,
            "identity": "v0" if part == "skin" else None,
            "issue": "#725",
            "task_id": sp.get("task_id"),
            "consumed_credits": item.get("credits"),
            "prompt": sp.get("prompt"),
            "enable_original_uv": sp.get("enable_original_uv"),
            "enable_pbr": True,
            "source_resolution": "8k",
            "tiers": {"broadcast": {"px": BROADCAST, "path": "."}, "laptop": {"px": LAPTOP, "path": "laptop"}},
            "maps": info["maps"],
            "source_sha256": info["source_sha256"],
            "source_provenance_sha256": sha256_file(os.path.join(pack, "textures_8k", part, "provenance.json")),
            "licence": licence_block(lic, "https://www.meshy.ai (Retexture)",
                                     "Generated with Meshy Retexture on the owner's paid plan from Sprite Forge's own "
                                     "Gaelic mesh. Broadcast is 4K and laptop is 2K, from the 8K source whose sha256 "
                                     "is recorded here. Soccer textures are a different directory."),
            "source": source,
        }
        for extra in ("uv_remap", "jersey_desaturation", "skin", "boots"):
            if extra in info:
                prov[extra] = info[extra]
        with open(os.path.join(dest, "provenance.json"), "w", encoding="utf-8") as f:
            json.dump(prov, f, indent=1)
            f.write("\n")
        report[part] = {k: info[k] for k in info if k != "maps"}
        report[part]["dir"] = dest
    return report, previews


def _events():
    return {"hit_start": -1, "hit_end": -1, "ball_contact": -1, "throw_release": -1,
            "shoot": -1, "reload": -1, "footsteps": []}


def _ensure_game_move(pack_path, name, meta, desc, clip):
    data = json.load(open(pack_path, encoding="utf-8"))
    dur = float(meta["duration"])
    frames = max(8, min(14, int(round(dur * 4))))
    move = {"name": name, "library": meta["library"], "frames": frames, "fps": 12, "loop": False,
            "category": meta["category"], "events": _events(), "desc": desc[:120], "prefer": [clip]}
    found = False
    for m in data["moves"]:
        if m["name"] == name:
            pref = list(m.get("prefer") or [])
            if clip not in pref:
                pref.append(clip)
            m["prefer"] = pref
            found = True
            break
    if not found:
        data["moves"].append(move)
    _dump(pack_path, data)


def _ensure_prompt(path, name, meta, prompt, reuse=None):
    data = json.load(open(path, encoding="utf-8"))
    if name in data["moves"]:
        return
    entry = {"duration": meta["duration"], "loop": False, "prompt": prompt}
    if reuse:
        entry = {"category": meta["category"], "duration": meta["duration"], "loop": False,
                 "library": meta["library"], "reuse": reuse, "prompt": prompt}
    elif "category" in next(iter(data["moves"].values()), {}):
        entry["category"] = meta["category"]
        entry["library"] = meta["library"]
    if len(prompt) > 400 and not reuse:
        raise SystemExit("%s prompt is %d characters (Meshy allows 400)" % (name, len(prompt)))
    data["moves"][name] = entry
    _dump(path, data)


def ingest_motions(pack, manifest, lic, paths, wire, log):
    from . import meshy_cli as MC
    items = [it for it in manifest["items"] if it.get("category") == "motion"]
    if not items:
        return []
    src_dir = os.path.join(pack, "motions")
    os.makedirs(paths["motion_src"], exist_ok=True)
    prov_src = os.path.join(src_dir, "provenance.json")
    if os.path.isfile(prov_src):
        shutil.copyfile(prov_src, os.path.join(paths["motion_src"], "provenance.json"))
    rows = []
    for it in items:
        move = it["clip_name"].replace("mz_gaelic_", "")
        bvh = os.path.join(src_dir, move + ".bvh")
        expect = _sha_of(it, move + ".bvh")
        _verify(bvh, expect, log)
        dst = os.path.join(paths["motion_src"], move + ".bvh")
        shutil.copyfile(bvh, dst)
        task = it["tasks"][0]
        with open(os.path.join(paths["motion_src"], move + ".task.json"), "w", encoding="utf-8") as f:
            json.dump({"id": task.get("task_id"), "status": "SUCCEEDED", "consumed_credits": task.get("credits"),
                       "prompt": task.get("prompt"), "duration": (task.get("params") or {}).get("duration"),
                       "mode": "swift", "licence": licence_block(lic, "https://www.meshy.ai (Text to Motion)",
                                                                "Swift BVH. Prime was unavailable in the generation region.")}, f, indent=1)
            f.write("\n")
        prompt = task.get("prompt") or ""
        rec_p, bad = MC.import_clip(dst, it["clip_name"], False, paths["motion_lib"], "gaelic", move, prompt)
        checks = []
        if rec_p and not bad:
            status = "pass"
            log("motion %s -> %s  ok" % (move, it["clip_name"]))
        else:
            status = "fail"
            log("motion %s FAILED check_motion: %s" % (move, "; ".join(bad or ["import failed"])))
            log("  source kept at %s; not added to a prefer list" % dst)
        if rec_p and not bad:
            # re-read the check rows (import_clip only returns failures)
            import sys
            sys.path.insert(0, os.path.join(HERE, "tools"))
            import check_motion as CM
            rec = json.load(open(rec_p, encoding="utf-8"))
            checks = [{"area": a, "ok": ok, "text": t} for a, ok, t in CM.check_clip(rec, move)]
        else:
            checks = [{"area": "check", "ok": False, "text": x} for x in (bad or ["import failed"])]
        with open(os.path.join(paths["motion_src"], move + ".check.json"), "w", encoding="utf-8") as f:
            json.dump({"clip": it["clip_name"], "move": move, "status": status, "checks": checks}, f, indent=1)
            f.write("\n")
        if status == "pass" and wire:
            meta = MOVE_META[move]
            desc = prompt
            # The core gaelic pack is the counted 36-move corpus. New clips go on gaelic_full.
            gp = os.path.join(paths["packs"], "gaelic_full.json")
            if os.path.isfile(gp):
                _ensure_game_move(gp, move, meta, desc, it["clip_name"])
                log("game_packs/gaelic_full.json prefers %s" % it["clip_name"])
            full = os.path.join(paths["prompts"], "gaelic_full.json")
            if os.path.isfile(full):
                _ensure_prompt(full, move, meta, prompt, reuse=it["clip_name"])
        rows.append({"move": move, "clip": it["clip_name"], "status": status,
                     "problems": bad or [], "checks": checks})
    return rows


def _thumb(im, side):
    t = im.convert("RGB").copy()
    t.thumbnail((side, side))
    return t


def write_previews(previews, prop_report, out_dir, log):
    os.makedirs(out_dir, exist_ok=True)
    paths = {}
    if "jersey_before" in previews and "jersey" in previews:
        b = _thumb(previews["jersey_before"], 640)
        a = _thumb(previews["jersey"], 640)
        canvas = Image.new("RGB", (b.width + a.width + 24, max(b.height, a.height) + 36), (245, 245, 245))
        canvas.paste(b, (8, 28))
        canvas.paste(a, (b.width + 16, 28))
        d = ImageDraw.Draw(canvas)
        d.text((8, 6), "jersey base colour before", fill=(20, 20, 20))
        d.text((b.width + 16, 6), "after desaturation (county tint)", fill=(20, 20, 20))
        p = os.path.join(out_dir, "jersey_before_after.png")
        canvas.save(p, optimize=True)
        paths["jersey_before_after"] = p
    names = [n for n in ("jersey", "shorts", "socks", "boots", "skin") if n in previews]
    if names:
        thumbs = [_thumb(previews[n], 360) for n in names]
        w = sum(t.width for t in thumbs) + 8 * (len(thumbs) + 1)
        h = max(t.height for t in thumbs) + 36
        sheet = Image.new("RGB", (w, h), (250, 250, 250))
        d = ImageDraw.Draw(sheet)
        x = 8
        for n, t in zip(names, thumbs):
            sheet.paste(t, (x, 28))
            d.text((x, 6), n, fill=(20, 20, 20))
            x += t.width + 8
        p = os.path.join(out_dir, "texture_contact_sheet.png")
        sheet.save(p, optimize=True)
        paths["contact_sheet"] = p
    lines = ["prop scale (longest axis, metres)"]
    for name, info in prop_report.items():
        sc = info.get("scale")
        if sc:
            lines.append("%s  %.4f -> %.4f  (target %.3f)" % (name, sc["original_longest_m"], sc["rescaled_longest_m"], sc["target_m"]))
        else:
            lines.append("%s  copied at the Meshy size" % name)
    img = Image.new("RGB", (720, 28 + 22 * len(lines)), (255, 255, 255))
    d = ImageDraw.Draw(img)
    for i, line in enumerate(lines):
        d.text((12, 8 + i * 22), line, fill=(15, 15, 15))
    p = os.path.join(out_dir, "prop_scale_summary.png")
    img.save(p, optimize=True)
    paths["prop_scales"] = p
    log("previews -> %s" % out_dir)
    root = os.path.abspath(HERE)
    portable = {}
    for key, path in paths.items():
        ap = os.path.abspath(path)
        try:
            rel = os.path.relpath(ap, root)
        except ValueError:
            rel = ap
        portable[key] = rel if not rel.startswith("..") else ap
    return portable


def ingest_pack(pack_dir, root=None, wire=True, previews=None, log=print):
    """Install `pack_dir` (an unpacked Meshy pack with MANIFEST.json) into Sprite Forge.

    `root` is the sprite_forge directory. The Studio calls this function; so does
    `forge.py meshy ingest-pack`.
    """
    pack_dir = os.path.abspath(pack_dir)
    man_path = os.path.join(pack_dir, "MANIFEST.json")
    if not os.path.isfile(man_path):
        raise SystemExit("no MANIFEST.json in %s" % pack_dir)
    manifest = json.load(open(man_path, encoding="utf-8"))
    lic = require_owned(manifest)
    spec_path = os.path.join(pack_dir, "textures_8k", "textures_gaelic.json")
    if not os.path.isfile(spec_path):
        raise SystemExit("pack has no textures_8k/textures_gaelic.json")
    spec = json.load(open(spec_path, encoding="utf-8"))
    from .meshy_cli import check_texture_prompts
    check_texture_prompts(spec)
    terms = [t.lower() for t in spec.get("rules", {}).get("forbid_terms", [])]
    texts = []
    for it in manifest["items"]:
        for t in it.get("tasks") or []:
            if t.get("prompt"):
                texts.append(("%s prompt" % it["item"], t["prompt"]))
            if t.get("texture_prompt"):
                texts.append(("%s texture" % it["item"], t["texture_prompt"]))
    scan_forbidden(texts, terms)
    paths = _roots(root)
    items = _item_map(manifest)
    log("ingest %s (%d items, %s)" % (manifest.get("pack"), len(manifest["items"]), lic["spdx"]))
    hero = ingest_hero(pack_dir, items["gaelic_hero_ref"], lic, paths["hero"], log) if "gaelic_hero_ref" in items else None
    props = {}
    for it in manifest["items"]:
        if it.get("category") == "prop":
            props[it["item"]] = ingest_prop(pack_dir, it, lic, paths["props"], log)
    textures, preview_ims = ingest_textures(pack_dir, manifest, lic, paths["tex"],
                                           os.path.join(paths["prompts"], "textures_gaelic.json"), log)
    motions = ingest_motions(pack_dir, manifest, lic, paths, wire, log)
    prev_dir = previews or os.path.join(paths["root"], "previews", "meshy_ingest")
    preview_paths = write_previews(preview_ims, props, prev_dir, log)
    failed = [m for m in motions if m["status"] != "pass"]
    report = {"ok": True, "pack": manifest.get("pack"), "licence": lic["spdx"], "meshy_plan": lic.get("meshy_plan"),
              "hero": hero, "props": {k: {"scale": v.get("scale"), "dir": v["dir"]} for k, v in props.items()},
              "textures": textures, "motions": motions, "previews": preview_paths,
              "motion_failures": [m["move"] for m in failed]}
    rep = os.path.join(paths["tex"], "ingest_report.json")
    os.makedirs(os.path.dirname(rep), exist_ok=True)
    with open(rep, "w", encoding="utf-8") as f:
        json.dump(report, f, indent=1)
        f.write("\n")
    log("ingest done. motion failures: %s" % (", ".join(report["motion_failures"]) or "none"))
    report["preview"] = preview_paths.get("contact_sheet")
    return report
