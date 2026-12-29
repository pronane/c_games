"""The FC 25 look map step (#546): put lookmaps' maps and haircards' cards into a squad GLB, split a web file,
check the budgets.

    from sforge import lookbuild as LB
    LB.build_maps(glb, look_dir, meshy_root, source_png, prefixes)   # kit / decal / skin / hair-card maps -> look_dir
    LB.apply_look(glb, glb, look_dir, prefixes)                       # hair cards + LODs, maps wired into materials
    LB.web_split(glb, web_glb)                                        # LOD1/LOD2 only, maps <= 512 px
    LB.budgets(glb, web_glb, prefixes)                                # sizes and LOD0 triangles against #546

What lands in the GLB (all standard glTF, so any viewer shows it; Arena FC's kit shader reads the extras):
  kit materials (jersey, shorts, socks, boots)   normalTexture + occlusionTexture + metallicRoughnessTexture (ORM),
                                                 each with KHR_texture_transform onto the garment's rect of the kit
                                                 atlas; extras.kit_detail = the grey detail map for the team tint
  skin_vN                                        2K albedo (JPEG q95) in place of the 1K one, its own 2K normal + ORM
  hair_cards_vN                                  the shared strand atlas, alpha-tested, extras.alpha_to_coverage
  LOD2 copies                                    the same material (same name, extras.lod2_of) without its normal
                                                 map, on every _lod2 node
  asset.extras.decal_atlas                       the crest / lettering atlas and its island layout
"""
from __future__ import annotations

import io
import json
import re
import os
import struct

import numpy as np
from PIL import Image

from . import haircards as H
from . import lookmaps as LM
from .glbpack import read_glb

KIT = ("jersey", "shorts", "socks", "boots")
def _desktop_budget_mb(default=1024.0):
    """The desktop player file's budget from schemas/asset_budgets.json (one source: owner, 14 Dec 2026 raised it to
    1024 MB for more faces; this copy had stayed at #546's 120 MB)."""
    import json
    try:
        with open(os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "schemas", "asset_budgets.json")) as f:
            return float(json.load(f)["tiers"]["desktop"]["models_and_textures_max_mb"])
    except (OSError, KeyError, ValueError):
        return default


BUDGET = {"desktop_mb": _desktop_budget_mb(), "web_mb": 25.0, "lod0_tris": 45000, "hair_card_tris": H.MAX_TRIS}
OPTIONAL = ("sleeves", "gloves", "trousers")          # keeper / staff layers, hidden on outfield players


def _png(a):
    b = io.BytesIO()
    Image.fromarray((np.clip(a, 0, 1) * 255 + .5).astype(np.uint8)).save(b, "PNG", optimize=True)
    return b.getvalue()


def _mime(raw):
    return "image/jpeg" if raw[:3] == b"\xff\xd8\xff" else "image/png"


# ------------------------------------------------------------------------------------------------ maps
def meshy_roots(meshy_root, boot_prop, work):
    """A maps root for kit_maps: Meshy Retexture's garments, and the boots from the Meshy boot prop (its own UVs
    laid into the boots panels) when there is one."""
    if not boot_prop or not os.path.isfile(os.path.join(boot_prop, "model.glb")):
        return meshy_root
    from . import lookprops as LP
    root = os.path.join(work, "meshy_maps")
    os.makedirs(root, exist_ok=True)
    for g in KIT:
        if g != "boots" and os.path.isdir(os.path.join(meshy_root, g)) and not os.path.exists(os.path.join(root, g)):
            os.symlink(os.path.abspath(os.path.join(meshy_root, g)), os.path.join(root, g))
    LP.boot_maps(boot_prop, root)
    prov = os.path.join(boot_prop, "provenance.json")
    if os.path.isfile(prov):
        import shutil
        shutil.copy(prov, os.path.join(root, "boots", "provenance.json"))
    return root


def build_maps(glb, look_dir, meshy_root, source_png, prefixes, boot_prop=None, log=print):
    """Every map of the look into look_dir: kit/, skin/, decal_atlas, hair_cards.png; -> look.json.
    boot_prop: a Meshy prop folder (model.glb + maps) whose boot replaces the tailored boots (lookprops)."""
    from .tailor import read_parts
    os.makedirs(look_dir, exist_ok=True)
    first = prefixes[0]
    parts = read_parts(glb, first)
    root = meshy_roots(meshy_root, boot_prop, look_dir)
    if root != meshy_root:
        from . import lookprops as LP
        parts["boots"] = LP.fit_boots(os.path.join(boot_prop, "model.glb"), parts["boots"])
    kit = LM.kit_maps(root, os.path.join(look_dir, "kit"), {g: parts[g] for g in KIT if g in parts}, log=log)
    if root != meshy_root:
        kit["boot_prop"] = os.path.abspath(boot_prop)
    lay = LM.decal_atlas(os.path.join(look_dir, "kit"))
    skin = LM.identity_skins(glb, source_png, os.path.join(look_dir, "skin"), [p.rstrip("_") for p in prefixes], log=log)
    atlas = H.strand_atlas()
    Image.fromarray((atlas * 255 + .5).astype(np.uint8), "RGBA").save(os.path.join(look_dir, "hair_cards.png"), optimize=True)
    meta = {"issue": 546, "kit": kit, "decal_layout": lay, "skin": skin, "hair_cards": "hair_cards.png",
            "boot_prop": os.path.abspath(boot_prop) if root != meshy_root else None}
    with open(os.path.join(look_dir, "look.json"), "w") as f:
        json.dump(meta, f, indent=1)
    return meta


# ------------------------------------------------------------------------------------------------ GLB
def patch_glb(path, fn, out=None):
    """Rewrite a GLB's JSON in place (fn(json) mutates it); the binary chunk is kept as is."""
    j, buf = read_glb(path)
    fn(j)
    js = json.dumps(j, separators=(",", ":")).encode()
    while len(js) % 4:
        js += b" "
    b = bytes(buf)
    while len(b) % 4:
        b += b"\0"
    data = struct.pack("<III", 0x46546C67, 2, 12 + 8 + len(js) + 8 + len(b)) + struct.pack("<II", len(js), 0x4E4F534A) + js + \
        struct.pack("<II", len(b), 0x004E4942) + b
    open(out or path, "wb").write(data)
    return len(data)


def boot_parts(glb, prefixes, boot_prop, log=print):
    """{prefix: {"boots", "boots_lod1", "boots_lod2"}} from the Meshy boot, fitted per identity."""
    from . import lookprops as LP
    from .tailor import read_parts
    out = {}
    for pre in prefixes:
        tb = read_parts(glb, pre)["boots"]
        b = LP.fit_boots(os.path.join(boot_prop, "model.glb"), tb)
        lods = LP.prop_lods(b)
        out[pre] = {"boots": b, "boots_lod1": lods[0], "boots_lod2": lods[1]}
        log("  boots %s Meshy prop %d tris (LOD %s)" % (pre, len(b.F), " / ".join(str(len(q.F)) for q in lods)))
    return out


def hair_parts(glb, prefixes, images=None, log=print):
    """{prefix: {part: Part or None}} of hair cards, base shells and their LODs (old shell LODs dropped), and the
    card materials."""
    from . import skinlod as SL
    from .tailor import read_parts
    images = images if images is not None else LM.glb_images(glb)
    heads = LM.head_joints(glb)
    by_prefix, mats, styles = {}, {}, {}
    for i, pre in enumerate(prefixes):
        parts = {k: v for k, v in read_parts(glb, pre).items() if "_lod" not in k}
        if str(getattr(parts.get("hair"), "material", "")).startswith("hair_cards"):
            styles[pre] = "cards already"            # a GLB that has the look: its cards stay (the shells are gone)
            continue
        new, style, colour = H.identity_hair(parts, images, heads, seed=11 + i)
        new["hair"].material = "hair_cards_" + pre.rstrip("_")
        mats[new["hair"].material] = H.card_material(new["hair"].material, colour)
        lods = SL.worn_levels(new)
        add = dict(new)
        for name in ("hair", "hairinner"):
            for k in (1, 2):
                # every level that shows gets its own node (the manifest row says 1 for both levels); a level
                # that is gone (cards at LOD2 over a base) has none, so the part simply ends there
                add["%s_lod%d" % (name, k)] = lods[name][k - 1] if name in lods else None
        if "hairinner" not in new:
            add["hairinner"] = None
        by_prefix[pre] = add
        styles[pre] = style
        log("  hair %s %-8s %d cards, %d tris (+ base %s)" % (pre, style, new["hair"].extras.get("cards", 0), len(new["hair"].F),
                                                             len(new["hairinner"].F) if "hairinner" in new else "-"))
    return by_prefix, mats, styles


def apply_look(glb_in, glb_out, look_dir, prefixes, hair=True, log=print):
    from .tailor import replace_parts
    meta = json.load(open(os.path.join(look_dir, "look.json")))
    kitd, skind = os.path.join(look_dir, "kit"), os.path.join(look_dir, "skin")
    images = {}
    for g, gm in meta["kit"]["garments"].items():
        for k, fn in gm["files"].items():
            images["kit_%s_%s" % (g, k)] = (open(os.path.join(kitd, fn), "rb").read(), "image/png")
    images["kit_decal_atlas"] = (open(os.path.join(kitd, "decal_atlas.png"), "rb").read(), "image/png")
    for ident, r in meta["skin"]["identities"].items():
        for k in ("normal", "orm"):
            images["skin_%s_%s" % (ident, k)] = (open(os.path.join(skind, r["files"][k]), "rb").read(), "image/png")
    images["hair_cards"] = (open(os.path.join(look_dir, meta["hair_cards"]), "rb").read(), "image/png")
    albedo = {r["source_image"]: open(os.path.join(skind, r["files"]["albedo"]), "rb").read()
              for r in meta["skin"]["identities"].values()}
    by_prefix, mats, styles = (hair_parts(glb_in, prefixes, log=log) if hair else ({}, {}, {}))
    if meta.get("boot_prop"):
        for pre, add in boot_parts(glb_in, prefixes, meta["boot_prop"], log=log).items():
            by_prefix.setdefault(pre, {}).update(add)
    mats_rp = {k: {"color": v["pbrMetallicRoughness"]["baseColorFactor"][:3], "image": "hair_cards", "alpha": "MASK",
                   "cutoff": .5, "double": True, "roughness": .55} for k, v in mats.items()}

    def swap(i, im, raw):
        return albedo.get(im.get("name"))
    replace_parts(glb_in, glb_out, by_prefix, materials=mats_rp, images=images, image_filter=swap)

    def wire(j):
        imgs = j["images"]
        img_ix = {im.get("name"): k for k, im in enumerate(imgs)}
        texs = j.setdefault("textures", [])
        tex_of = {}

        def tex(name):
            if name not in tex_of:
                texs.append({"source": img_ix[name], "sampler": 0, "name": name})
                tex_of[name] = len(texs) - 1
            return tex_of[name]
        mats_j = j["materials"]
        by_name = {}
        for m in mats_j:                                   # the first of a name: LOD2 copies share it
            by_name.setdefault(m["name"], m)
        for g, gm in meta["kit"]["garments"].items():
            m = by_name.get(g)
            if m is None:
                continue
            tt = {"KHR_texture_transform": {"offset": gm["KHR_texture_transform"]["offset"], "scale": gm["KHR_texture_transform"]["scale"]}}
            m["normalTexture"] = {"index": tex("kit_%s_normal" % g), "scale": 1.0, "extensions": tt}
            m["occlusionTexture"] = {"index": tex("kit_%s_orm" % g), "strength": 1.0, "extensions": tt}
            pbr = m.setdefault("pbrMetallicRoughness", {})
            pbr["metallicRoughnessTexture"] = {"index": tex("kit_%s_orm" % g), "extensions": tt}
            pbr["metallicFactor"], pbr["roughnessFactor"] = 1.0, 1.0
            m.setdefault("extras", {})["kit_detail"] = {"index": tex("kit_%s_detail" % g), "KHR_texture_transform": tt["KHR_texture_transform"],
                                                        "encoding": gm["detail_encoding"]}
        for ident in meta["skin"]["identities"]:
            m = by_name.get("skin_" + ident)
            if m is None:
                continue
            m["normalTexture"] = {"index": tex("skin_%s_normal" % ident), "scale": 1.0}
            m["occlusionTexture"] = {"index": tex("skin_%s_orm" % ident), "strength": 1.0}
            pbr = m.setdefault("pbrMetallicRoughness", {})
            pbr["metallicRoughnessTexture"] = {"index": tex("skin_%s_orm" % ident)}
            pbr["metallicFactor"], pbr["roughnessFactor"] = 1.0, 1.0
        for k, v in mats.items():
            if k in by_name:
                by_name[k].setdefault("extras", {}).update(v["extras"])
        # LOD2 drops normal maps: a <material>_lod2 copy without normalTexture on every _lod2 node
        lod2_of = {}
        for nd in j["nodes"]:
            if "mesh" not in nd or not nd.get("name", "").endswith("_lod2"):
                continue
            for pr in j["meshes"][nd["mesh"]]["primitives"]:
                mi = pr.get("material")
                if mi is None or "normalTexture" not in mats_j[mi]:
                    continue
                twin = next((k for k, m in enumerate(mats_j) if m.get("extras", {}).get("lod2_of") == mi), None)
                if twin is not None:                       # applied before: reuse its LOD2 copy
                    lod2_of[mi] = twin
                if mi not in lod2_of:
                    c = json.loads(json.dumps(mats_j[mi]))
                    # same name on purpose: the game finds its layers by material name (SoccerClipRig.Tint:
                    # "jersey", "skin_v0", "hair_..."), so a renamed copy would lose the team tint at LOD2
                    c.pop("normalTexture", None)
                    c.setdefault("extras", {}).update({"lod2_of": mi, "normal_map": False})
                    mats_j.append(c)
                    lod2_of[mi] = len(mats_j) - 1
                pr["material"] = lod2_of[mi]
        used = set(j.get("extensionsUsed", []))
        used.add("KHR_texture_transform")
        j["extensionsUsed"] = sorted(used)
        ex = j["asset"].setdefault("extras", {})
        ex["decal_atlas"] = {"texture": tex("kit_decal_atlas"), "layout": meta["decal_layout"]}
        ex["look"] = {"sprite_forge": "v11.46 sforge.lookmaps/haircards", "issue": 546, "hair_styles": styles,
                      "kit_maps": {g: {"rect": gm["rect"], "size": gm["size"]} for g, gm in meta["kit"]["garments"].items()}}
    patch_glb(glb_out, wire)
    _fix_mimes(glb_out)
    dedupe_and_prune(glb_out)
    return styles


def _fix_mimes(path):
    j, buf = read_glb(path)

    def fn(jj):
        for im in jj.get("images", []):
            if "bufferView" in im:
                bv = jj["bufferViews"][im["bufferView"]]
                o = bv.get("byteOffset", 0)
                im["mimeType"] = _mime(bytes(buf[o:o + 4]))
    patch_glb(path, fn)


# ------------------------------------------------------------------------------------------------ web
DESKTOP_ONLY_ANIM = ("soccer_scd_",)


def _drop_unused_materials(j):
    """materials no kept mesh uses go (dedupe_and_prune then drops their textures and images)"""
    used = sorted({p["material"] for m in j["meshes"] for p in m["primitives"] if "material" in p})
    new = {o: n for n, o in enumerate(used)}
    j["materials"] = [j["materials"][o] for o in used]
    for m in j["meshes"]:
        for p in m["primitives"]:
            if "material" in p:
                p["material"] = new[p["material"]]
    # textures and images no kept material uses
    refs = []

    def walk(o):
        if isinstance(o, dict):
            if "index" in o:                     # a textureInfo (baseColorTexture, normalTexture ...)
                refs.append(o)
            for v in o.values():
                walk(v)
        elif isinstance(o, list):
            for v in o:
                walk(v)
    walk(j["materials"])
    tex = sorted({r["index"] for r in refs})
    tnew = {o: n for n, o in enumerate(tex)}
    for r in refs:
        r["index"] = tnew[r["index"]]
    j["textures"] = [j["textures"][o] for o in tex]
    imgs = sorted({t["source"] for t in j["textures"]})
    inew = {o: n for n, o in enumerate(imgs)}
    for t in j["textures"]:
        t["source"] = inew[t["source"]]
    j["images"] = [j["images"][o] for o in imgs]



def prune_empty_part_nodes(path):
    """Identity part nodes left without a mesh (tailor.replace_parts drops a part's mesh but keeps its node: a face
    swapped in with its old hair dropped kept an empty v14_hair beside the new one, 19 Dec) go, and every node index
    (scene roots, children, skin joints and skeletons, animation targets) is renumbered.  -> nodes removed."""
    import re
    j, _ = read_glb(path)
    nodes = j.get("nodes", [])
    used = set()
    for sk in j.get("skins", []):
        used.update(sk.get("joints", []))
        if "skeleton" in sk:
            used.add(sk["skeleton"])
    for an in j.get("animations", []):
        for ch in an.get("channels", []):
            if "node" in ch.get("target", {}):
                used.add(ch["target"]["node"])
    drop = {k for k, n in enumerate(nodes)
            if re.match(r"v\d+_", n.get("name", "")) and k not in used
            and not any(x in n for x in ("mesh", "children", "skin", "camera", "extensions"))}
    if not drop:
        return 0
    keep = [k for k in range(len(nodes)) if k not in drop]
    new = {old: i for i, old in enumerate(keep)}

    def fix(jj):
        jj["nodes"] = [jj["nodes"][k] for k in keep]
        for n in jj["nodes"]:
            if "children" in n:
                n["children"] = [new[c] for c in n["children"] if c in new]
        for sc in jj.get("scenes", []):
            sc["nodes"] = [new[c] for c in sc.get("nodes", []) if c in new]
        for sk in jj.get("skins", []):
            sk["joints"] = [new[c] for c in sk["joints"]]
            if "skeleton" in sk:
                sk["skeleton"] = new[sk["skeleton"]]
        for an in jj.get("animations", []):
            for ch in an.get("channels", []):
                if "node" in ch.get("target", {}):
                    ch["target"]["node"] = new[ch["target"]["node"]]
    patch_glb(path, fix)
    return len(drop)


def prune_unused(path):
    """materials, textures and images no mesh uses any more go, and their bytes with them (the buffer is rebuilt)"""
    from .tailor import replace_parts
    patch_glb(path, _drop_unused_materials)
    replace_parts(path, path, {})


def web_split(glb_in, glb_out, max_size=512, prefixes=None, web_identities=None):
    """The web LOD file: every part's LOD0 mesh dropped where it has a _lod1 (LOD1 is the web's first level),
    images down to `max_size` - eyes, lashes and brows 128, hair and normal / ORM maps 256, as they are seen from
    LOD1 distance (opaque maps as 4:4:4 JPEG q92, alpha maps as PNG); skin weights as normalised bytes."""
    from .tailor import replace_parts
    j, _ = read_glb(glb_in)
    names = {nd.get("name") for nd in j["nodes"] if "mesh" in nd}
    drop = {}
    for nm in names:
        if nm + "_lod1" in names:
            pre, part = nm.split("_", 1)
            drop.setdefault(pre + "_", {})[part] = None
    # desktop-only identities (#736: synthetic people past the web budget): only v0 .. v<web_identities - 1> ship
    if web_identities is not None:
        for nm in names:
            m = re.match(r"v(\d+)_(.+)$", nm or "")
            if m and int(m.group(1)) >= web_identities:
                drop.setdefault("v%s_" % m.group(1), {})[m.group(2)] = None

    def cap(name):
        # the web starts at LOD1 distance: an eye is a few pixels, hair and fine relief a few dozen
        n = name or ""
        if n.startswith("eyes") or n.startswith("eyelashes") or n.startswith("eyebrows"):
            return min(max_size, 128)
        if n.startswith("hair") or n.endswith("_normal") or n.endswith("_orm"):
            return min(max_size, 256)
        return max_size

    def shrink(i, im, raw):
        pim = Image.open(io.BytesIO(raw))
        lim = cap(im.get("name"))
        if max(pim.size) <= lim:
            return None
        s = lim / max(pim.size)
        pim = pim.resize((max(1, int(pim.size[0] * s)), max(1, int(pim.size[1] * s))), Image.LANCZOS)
        b = io.BytesIO()
        if pim.mode in ("RGBA", "LA", "P"):
            pim.save(b, "PNG", optimize=True)
        else:                                       # colour, normals and ORM alike: 4:4:4 JPEG keeps normals usable
            pim.convert("RGB").save(b, "JPEG", quality=92, subsampling=0)
        return b.getvalue()
    n = replace_parts(glb_in, glb_out, drop, image_filter=shrink)
    if web_identities is not None:
        prune_unused(glb_out)                     # the desktop-only identities' skins, eyes and hair maps
    _fix_mimes(glb_out)
    quantize_weights(glb_out)
    # desktop-only clips (Arena: extra captured moves past the web budget, named soccer_scd_*): the web budget
    # binds the web file only (owner, 6 Dec 2026), so the desktop keeps every move and the web file leaves these out
    patch_glb(glb_out, lambda jj: jj.__setitem__("animations", [a for a in jj.get("animations", [])
                                                                if not a.get("name", "").startswith(DESKTOP_ONLY_ANIM)]))
    dedupe_and_prune(glb_out)
    patch_glb(glb_out, lambda jj: jj["asset"].setdefault("extras", {}).update(
        {"web_split": {"issue": 546, "first_level": 1, "max_image": max_size}}))
    return os.path.getsize(glb_out)


def _write(path, j, out):
    while len(out) % 4:
        out.append(0)
    j["buffers"] = [{"byteLength": len(out)}]
    js = json.dumps(j, separators=(",", ":")).encode()
    while len(js) % 4:
        js += b" "
    data = struct.pack("<III", 0x46546C67, 2, 12 + 8 + len(js) + 8 + len(out)) + struct.pack("<II", len(js), 0x4E4F534A) + js + \
        struct.pack("<II", len(out), 0x004E4942) + bytes(out)
    open(path, "wb").write(data)
    return len(data)


def dedupe_and_prune(path):
    """Clip keyframe-time inputs shared (a clip's channels mostly have identical times), then every accessor and
    buffer view nothing refers to dropped and the buffer repacked.  -> (accessors before, after)."""
    import hashlib
    j, buf = read_glb(path)
    acc, bvs = j["accessors"], j["bufferViews"]

    def raw(k):
        a = acc[k]
        bv = bvs[a["bufferView"]]
        o = bv.get("byteOffset", 0) + a.get("byteOffset", 0)
        n = a["count"] * {5126: 4, 5125: 4, 5123: 2, 5122: 2, 5121: 1, 5120: 1}[a["componentType"]] * \
            {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}[a["type"]]
        return bytes(buf[o:o + n])
    seen = {}
    for an in j.get("animations", []):
        for sm in an["samplers"]:
            k = sm["input"]
            if "bufferView" not in acc[k] or bvs[acc[k]["bufferView"]].get("byteStride"):
                continue
            key = (acc[k]["componentType"], acc[k]["type"], acc[k]["count"], hashlib.sha1(raw(k)).digest())
            sm["input"] = seen.setdefault(key, k)
    used = set()
    for m in j["meshes"]:
        for p in m["primitives"]:
            used.update(p["attributes"].values())
            if "indices" in p:
                used.add(p["indices"])
            for t in p.get("targets", []):
                used.update(t.values())
    for sk in j.get("skins", []):
        if "inverseBindMatrices" in sk:
            used.add(sk["inverseBindMatrices"])
    for an in j.get("animations", []):
        for sm in an["samplers"]:
            used.update((sm["input"], sm["output"]))
    n0 = len(acc)
    amap = {k: i for i, k in enumerate(sorted(used))}
    new_acc = [acc[k] for k in sorted(used)]
    vused = sorted({a["bufferView"] for a in new_acc if "bufferView" in a} |
                   {im["bufferView"] for im in j.get("images", []) if "bufferView" in im})
    vmap = {v: i for i, v in enumerate(vused)}
    out = bytearray()
    new_bv = []
    for v in vused:
        bv = dict(bvs[v])
        o = bv.get("byteOffset", 0)
        data = bytes(buf[o:o + bv["byteLength"]])
        while len(out) % 4:
            out.append(0)
        bv["byteOffset"] = len(out)
        bv["buffer"] = 0
        out += data
        new_bv.append(bv)
    for a in new_acc:
        if "bufferView" in a:
            a["bufferView"] = vmap[a["bufferView"]]
    for im in j.get("images", []):
        if "bufferView" in im:
            im["bufferView"] = vmap[im["bufferView"]]
    for m in j["meshes"]:
        for p in m["primitives"]:
            p["attributes"] = {k: amap[v] for k, v in p["attributes"].items()}
            if "indices" in p:
                p["indices"] = amap[p["indices"]]
            if "targets" in p:
                p["targets"] = [{k: amap[v] for k, v in t.items()} for t in p["targets"]]
    for sk in j.get("skins", []):
        if "inverseBindMatrices" in sk:
            sk["inverseBindMatrices"] = amap[sk["inverseBindMatrices"]]
    for an in j.get("animations", []):
        for sm in an["samplers"]:
            sm["input"], sm["output"] = amap[sm["input"]], amap[sm["output"]]
    j["accessors"], j["bufferViews"] = new_acc, new_bv
    _write(path, j, out)
    return n0, len(new_acc)


def quantize_weights(path):
    """WEIGHTS_0 as normalised unsigned bytes (core glTF, no extension): a quarter of the float size.  Each vertex's
    four bytes are rounded so they still sum to exactly 255."""
    j, buf = read_glb(path)
    acc, bvs = j["accessors"], j["bufferViews"]
    targets = set()
    for m in j["meshes"]:
        for p in m["primitives"]:
            k = p["attributes"].get("WEIGHTS_0")
            if k is not None and acc[k]["componentType"] == 5126:
                targets.add(k)
    new_views = {}
    for k in targets:
        a = acc[k]
        bv = bvs[a["bufferView"]]
        o = bv.get("byteOffset", 0) + a.get("byteOffset", 0)
        w = np.frombuffer(bytes(buf[o:o + a["count"] * 16]), np.float32).reshape(-1, 4).astype(np.float64)
        w = w / np.maximum(w.sum(1, keepdims=True), 1e-12)
        q = np.floor(w * 255).astype(np.int64)
        rest = 255 - q.sum(1)
        order = np.argsort(-(w * 255 - q), axis=1)
        for r in range(4):
            q[np.arange(len(q)), order[:, r]] += (rest > r)
        new_views[a["bufferView"]] = q.astype(np.uint8).tobytes()
        a["componentType"] = 5121
        a["normalized"] = True
        a.pop("byteOffset", None)
        a.pop("min", None)
        a.pop("max", None)
    out = bytearray()
    for i, bv in enumerate(bvs):
        o = bv.get("byteOffset", 0)
        data = new_views.get(i, bytes(buf[o:o + bv["byteLength"]]))
        while len(out) % 4:
            out.append(0)
        bv["byteOffset"] = len(out)
        bv["byteLength"] = len(data)
        bv.pop("byteStride", None) if i in new_views else None
        out += data
    _write(path, j, out)
    return len(targets)


# ------------------------------------------------------------------------------------------------ budgets
def budgets(glb, web_glb=None, prefixes=None):
    """Sizes and per-identity LOD0 triangles against BUDGET; -> (report dict, [failures])."""
    from .glbpack import _acc_bytes  # noqa: F401  (keeps the import surface small)
    j, _ = read_glb(glb)
    rep = {"desktop_mb": os.path.getsize(glb) / 1e6}
    if web_glb and os.path.isfile(web_glb):
        rep["web_mb"] = os.path.getsize(web_glb) / 1e6
    tris = {}
    hair = {}
    for nd in j["nodes"]:
        if "mesh" not in nd:
            continue
        nm = nd.get("name", "")
        if "_lod" in nm or "_" not in nm:
            continue
        pre, part = nm.split("_", 1)
        if prefixes and pre + "_" not in prefixes:
            continue
        if part in OPTIONAL:
            continue
        n = sum(j["accessors"][p["indices"]]["count"] // 3 for p in j["meshes"][nd["mesh"]]["primitives"])
        tris[pre] = tris.get(pre, 0) + n
        if part == "hair":
            hair[pre] = n
    rep["lod0_tris"] = tris
    rep["hair_card_tris"] = hair
    rep["normal_mapped_materials"] = sorted(m["name"] for m in j["materials"] if "normalTexture" in m)
    fails = []
    if rep["desktop_mb"] > BUDGET["desktop_mb"]:
        fails.append("desktop GLB %.1f MB > %.0f" % (rep["desktop_mb"], BUDGET["desktop_mb"]))
    if "web_mb" in rep and rep["web_mb"] > BUDGET["web_mb"]:
        fails.append("web GLB %.1f MB > %.0f" % (rep["web_mb"], BUDGET["web_mb"]))
    fails += ["%s LOD0 %d tris > %d" % (k, v, BUDGET["lod0_tris"]) for k, v in tris.items() if v > BUDGET["lod0_tris"]]
    fails += ["%s hair cards %d tris > %d" % (k, v, BUDGET["hair_card_tris"]) for k, v in hair.items() if v > BUDGET["hair_card_tris"]]
    return rep, fails
