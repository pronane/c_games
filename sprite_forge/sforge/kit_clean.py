"""Paint marks out of a generated kit texture (#830: no brand marks, crests or sponsors on any kit).

Text to 3D models learn football kits from real ones, so a "blank jersey" can still come back with a small sportswear
mark or crest on the chest. A mark like that is a small, high-contrast shape that sits wholly inside one kit colour.
UV seams, trim and other islands touch a different colour somewhere, so they are left alone.

find_marks()  -> the marks: kit colour, box, area, contrast
clean_dir()   -> inpaint those pixels in base_color and the same pixels in normal / roughness / metallic, write a
                 before/after QA sheet, and return a record for provenance.json. A person still reviews the QA sheet:
                 this removes what it finds, it does not prove nothing is left.
"""
from __future__ import annotations

import hashlib
import os

import cv2
import numpy as np

MAPS = ("base_color", "normal", "roughness", "metallic")


def _lab(bgr):
    return cv2.cvtColor(np.uint8([[bgr]]), cv2.COLOR_BGR2LAB)[0, 0].astype(np.float32)


def hex_bgr(h):
    h = h.lstrip("#")
    return (int(h[4:6], 16), int(h[2:4], 16), int(h[0:2], 16))


def _spec(v):
    return v if isinstance(v, dict) else {"hex": v, "inpaint": True}


def measured(lab, hx, search=45.0):
    """The texture's own shade of a kit colour: the median of the pixels near the prompt's colour (Meshy's shade
    varies from run to run), or None if under 2% of the texture is near it."""
    near = np.linalg.norm(lab - _lab(hex_bgr(hx)), axis=-1) < search
    if near.mean() < 0.02:
        return None
    return np.median(lab[near], axis=0)


def find_marks(img, colours, tol=24.0, min_area=150, max_frac=0.005, ring=20, enclosed=0.97, min_contrast=60.0):
    """Marks in a BGR image: components of non-kit pixels wholly inside one kit colour (a `ring`-pixel band around
    them is at least `enclosed` kit colour) that differ from it by at least `min_contrast` (CIELAB distance).
    The kit colour is measured from the texture itself. Each mark says whether its colour is set to be inpainted."""
    H, W = img.shape[:2]
    lab = cv2.cvtColor(img, cv2.COLOR_BGR2LAB).astype(np.float32)
    k_ring = np.ones((2 * ring + 1, 2 * ring + 1), np.uint8)
    out = []
    for name, v in colours.items():
        v = _spec(v)
        ref = measured(lab, v["hex"])
        if ref is None:
            continue
        kit = (np.linalg.norm(lab - ref, axis=-1) < tol).astype(np.uint8)
        n, lbl, st, _ = cv2.connectedComponentsWithStats((1 - kit).astype(np.uint8), 8)
        for i in range(1, n):
            x, y, w, h, a = (int(v) for v in st[i])
            if not (min_area <= a < W * H * max_frac) or x == 0 or y == 0 or x + w >= W or y + h >= H:
                continue
            y0, y1, x0, x1 = max(0, y - ring - 4), min(H, y + h + ring + 4), max(0, x - ring - 4), min(W, x + w + ring + 4)
            comp = (lbl[y0:y1, x0:x1] == i).astype(np.uint8)
            band = cv2.dilate(comp, k_ring) - comp
            if kit[y0:y1, x0:x1][band > 0].mean() < enclosed:
                continue
            L = lab[y0:y1, x0:x1]
            con = float(np.linalg.norm(L[comp > 0].mean(0) - L[band > 0].mean(0)))
            if con >= min_contrast:
                out.append(dict(colour=name, box=[x, y, w, h], area=a, contrast=round(con, 1), inpaint=bool(v.get("inpaint", True)),
                                _mask=(lbl == i)))
    return out


def find_dark_marks(img, colours, min_area=80, max_area=4000, around=25, kit_frac=0.6, darker=70.0):
    """Dark, elongated marks lying in a light kit colour (a mark on the shorts that runs off its UV island). Always
    flagged only: in a light colour the same test can find an iris or a seam, so a reviewer approves each one."""
    lab = cv2.cvtColor(img, cv2.COLOR_BGR2LAB).astype(np.float32)
    out = []
    for name, v in colours.items():
        v = _spec(v)
        ref = measured(lab, v["hex"])
        if ref is None or ref[0] < 150:
            continue
        kit = (np.linalg.norm(lab - ref, axis=-1) < 35).astype(np.uint8)
        dark = (lab[..., 0] < ref[0] - darker).astype(np.uint8)
        n, lbl, st, _ = cv2.connectedComponentsWithStats(dark, 8)
        for i in range(1, n):
            x, y, w, h, a = (int(q) for q in st[i])
            if not (min_area <= a < max_area) or max(w, h) < 2 * min(w, h):
                continue
            if kit[max(0, y - around):y + h + around, max(0, x - around):x + w + around].mean() > kit_frac:
                out.append(dict(colour=name, box=[x, y, w, h], area=a, contrast=None, inpaint=False, kind="dark_mark",
                                _mask=(lbl == i)))
    return out


def _grow(img, m, colours, pad=40, tol=85.0):
    """An approved mark's whole shape: nearby pixels of the mark's own colour that connect to it (the detector took
    only its darkest or whitest part). Seams and island edges are a different colour and are left alone."""
    H, W = img.shape[:2]
    x, y, w, h = m["box"]
    y0, y1, x0, x1 = max(0, y - pad), min(H, y + h + pad), max(0, x - pad), min(W, x + w + pad)
    lab = cv2.cvtColor(img[y0:y1, x0:x1], cv2.COLOR_BGR2LAB).astype(np.float32)
    seed = m["_mask"][y0:y1, x0:x1]
    col = lab[seed].mean(0)
    ref = measured(cv2.cvtColor(img, cv2.COLOR_BGR2LAB).astype(np.float32), _spec(colours[m["colour"]])["hex"])
    like = ((np.linalg.norm(lab - col, axis=-1) < tol) & (np.linalg.norm(lab - ref, axis=-1) > 25)).astype(np.uint8)
    n, lbl = cv2.connectedComponents(like, connectivity=8)
    keep = np.isin(lbl, np.unique(lbl[seed & (like > 0)])) & (lbl > 0)
    out = m["_mask"].copy()
    out[y0:y1, x0:x1] |= keep
    return out


def find_white_marks(img, colours, min_area=80, max_area=4000, around=25, kit_frac=0.6):
    """Pure white, elongated marks lying in the kit colour but not enclosed by it - a mark on a sock or a hem that runs
    off its UV island. Cream trim and piping are warm (CIELAB b* well above neutral) and are not taken."""
    lab = cv2.cvtColor(img, cv2.COLOR_BGR2LAB).astype(np.float32)
    white = ((lab[..., 0] > 235) & (np.abs(lab[..., 1] - 128) < 5) & (np.abs(lab[..., 2] - 128) < 6)).astype(np.uint8)
    n, lbl, st, _ = cv2.connectedComponentsWithStats(white, 8)
    out = []
    for name, v in colours.items():
        v = _spec(v)
        ref = measured(lab, v["hex"]) if v.get("inpaint", True) else None
        if ref is None:
            continue
        kit = (np.linalg.norm(lab - ref, axis=-1) < 35).astype(np.uint8)
        for i in range(1, n):
            x, y, w, h, a = (int(q) for q in st[i])
            if not (min_area <= a < max_area) or max(w, h) < 2 * min(w, h):
                continue
            if kit[max(0, y - around):y + h + around, max(0, x - around):x + w + around].mean() > kit_frac:
                out.append(dict(colour=name, box=[x, y, w, h], area=a, contrast=None, inpaint=True, kind="white_mark",
                                _mask=(lbl == i)))
    return out


def _inpaint(m_img, mask):
    mm = mask if m_img.shape[:2] == mask.shape else cv2.resize(mask, (m_img.shape[1], m_img.shape[0]), interpolation=cv2.INTER_NEAREST)
    if m_img.ndim == 3 and m_img.shape[2] == 4:
        return np.dstack([cv2.inpaint(np.ascontiguousarray(m_img[..., :3]), mm, 9, cv2.INPAINT_TELEA), m_img[..., 3]])
    if m_img.dtype == np.uint8:
        return cv2.inpaint(m_img, mm, 9, cv2.INPAINT_TELEA)
    lo = cv2.inpaint((m_img / 257.0).astype(np.uint8), mm, 9, cv2.INPAINT_TELEA).astype(np.float32) * 257.0
    sel = (mm > 0)[..., None] if m_img.ndim == 3 else mm > 0
    return np.where(sel, lo, m_img).astype(m_img.dtype)


def clean_glb(path, mask, paint=None):
    """The same inpaint on every texture embedded in a GLB (they all share the model's UVs); rewrites the binary
    chunk with the new image sizes. `paint(picture, kind)` replaces the inpaint (kind: base_color, normal or rough).
    Returns how many images were changed."""
    import json
    import struct
    with open(path, "rb") as f:
        d = f.read()
    if d[:4] != b"glTF":
        return 0
    jl = struct.unpack("<I", d[12:16])[0]
    j = json.loads(d[20:20 + jl])
    o = 20 + jl
    bl = struct.unpack("<I", d[o:o + 4])[0]
    buf = d[o + 8:o + 8 + bl]
    views = j.get("bufferViews", [])
    blobs = [buf[v.get("byteOffset", 0):v.get("byteOffset", 0) + v["byteLength"]] for v in views]
    changed = 0
    kinds = {}
    for m in j.get("materials", []):
        pbr = m.get("pbrMetallicRoughness", {})
        for t, k in ((pbr.get("baseColorTexture"), "base_color"), (pbr.get("metallicRoughnessTexture"), "rough"), (m.get("normalTexture"), "normal")):
            if t:
                kinds[j["textures"][t["index"]]["source"]] = k
    for ix, im in enumerate(j.get("images", [])):
        if "bufferView" not in im:
            continue
        raw = np.frombuffer(blobs[im["bufferView"]], np.uint8)
        pic = cv2.imdecode(raw, cv2.IMREAD_UNCHANGED)
        if pic is None:
            continue
        jpeg = "jpeg" in im.get("mimeType", "") or raw[:2].tobytes() == b"\xff\xd8"
        ok, enc = cv2.imencode(".jpg" if jpeg else ".png", paint(pic, kinds.get(ix, "")) if paint else _inpaint(pic, mask), [cv2.IMWRITE_JPEG_QUALITY, 95] if jpeg else [])
        if ok:
            blobs[im["bufferView"]] = enc.tobytes()
            changed += 1
    if not changed:
        return 0
    nb, off = bytearray(), 0
    for v, b in zip(views, blobs):
        v["byteOffset"], v["byteLength"] = len(nb), len(b)
        nb += b
        nb += b"\0" * (-len(nb) % 4)
    j["buffers"][0]["byteLength"] = len(nb)
    js = json.dumps(j, separators=(",", ":")).encode()
    js += b" " * (-len(js) % 4)
    total = 12 + 8 + len(js) + 8 + len(nb)
    with open(path, "wb") as f:
        f.write(b"glTF" + struct.pack("<II", 2, total) + struct.pack("<I", len(js)) + b"JSON" + js
                + struct.pack("<I", len(nb)) + b"BIN\0" + bytes(nb))
    return changed


def _sha(p):
    with open(p, "rb") as f:
        return hashlib.sha256(f.read()).hexdigest()


def clean_dir(d, colours, dry_run=False, approve=(), boxes_in=(), **kw):
    """Inpaint the marks found in d/base_color.png in every PBR map of d; write d/kit_clean_qa.png."""
    bc_p = os.path.join(d, "base_color.png")
    img = cv2.imread(bc_p, cv2.IMREAD_COLOR)
    if img is None:
        raise SystemExit("no base_color.png in %s" % d)
    marks = find_marks(img, colours, **kw)
    boxes = [m["box"] for m in marks]
    for m in find_white_marks(img, colours) + find_dark_marks(img, colours):     # not already taken by find_marks
        x, y, w, h = m["box"]
        if not any(bx <= x + w and x <= bx + bw and by <= y + h and y <= by + bh for bx, by, bw, bh in boxes):
            marks.append(m)
    for m in marks:                                         # a reviewer approved this flagged mark: paint it out too
        if not m["inpaint"] and tuple(m["box"][:2]) in {tuple(a) for a in approve}:
            m["inpaint"], m["approved_by_reviewer"] = True, True
            if m.get("kind") in ("dark_mark", "white_mark"):
                m["_mask"] = _grow(img, m, colours)
    if boxes_in:                                            # reviewer-drawn boxes: every off-kit pixel inside them
        lab = cv2.cvtColor(img, cv2.COLOR_BGR2LAB).astype(np.float32)
        for (name, x, y, w, h) in boxes_in:
            ref = measured(lab, _spec(colours[name])["hex"])
            mk = np.zeros(img.shape[:2], bool)
            sub = np.linalg.norm(lab[y:y + h, x:x + w] - ref, axis=-1) > 25
            mk[y:y + h, x:x + w] = sub
            marks.append(dict(colour=name, box=[x, y, w, h], area=int(sub.sum()), contrast=None, inpaint=True,
                              kind="reviewer_box", approved_by_reviewer=True, _mask=mk))
    rec = {"tool": "sforge/kit_clean.py", "colours": colours, "approved": [list(a) for a in approve],
           "reviewer_boxes": [list(b) for b in boxes_in],
           "marks": [{k: v for k, v in m.items() if not k.startswith("_")} for m in marks],
           "review": "human review of kit_clean_qa.png and the model is still required; marks with inpaint false are "
                     "only flagged (that colour also covers eyes, teeth and trim)"}
    if dry_run or not marks:
        return rec
    mask = np.zeros(img.shape[:2], np.uint8)
    for m in marks:
        if m["inpaint"]:
            mask[m["_mask"]] = 255
    mask = cv2.dilate(mask, np.ones((7, 7), np.uint8))                  # take the mark's soft edge too
    rec["inpainted"] = sum(m["inpaint"] for m in marks)
    before = img.copy()
    rec["before_sha256"], rec["after_sha256"] = {}, {}
    for nm in MAPS:
        p = os.path.join(d, nm + ".png")
        if not os.path.isfile(p):
            continue
        m_img = _inpaint(cv2.imread(p, cv2.IMREAD_UNCHANGED), mask)
        rec["before_sha256"][nm + ".png"] = _sha(p)
        cv2.imwrite(p, m_img)
        rec["after_sha256"][nm + ".png"] = _sha(p)
    rec["glb_images_cleaned"] = {}
    for g in sorted(os.listdir(d)):
        if g.endswith(".glb"):
            gp = os.path.join(d, g)
            rec["before_sha256"][g] = _sha(gp)
            rec["glb_images_cleaned"][g] = clean_glb(gp, mask)
            rec["after_sha256"][g] = _sha(gp)
    pv = os.path.join(d, "preview.png")                 # Meshy's thumbnail shows the kit before cleaning
    if os.path.isfile(pv):
        rec["preview_removed"] = _sha(pv)
        os.remove(pv)
    rec["fbx_removed"] = {}                         # FBX embeds the unclean textures and is not rewritten here
    for g in sorted(os.listdir(d)):
        if g.lower().endswith(".fbx"):
            rec["fbx_removed"][g] = _sha(os.path.join(d, g))
            os.remove(os.path.join(d, g))
    after = cv2.imread(bc_p, cv2.IMREAD_COLOR)
    tiles = []
    for m in marks:
        x, y, w, h = m["box"]
        pad = max(w, h) // 2 + 40
        y0, y1, x0, x1 = max(0, y - pad), y + h + pad, max(0, x - pad), x + w + pad
        pair = cv2.hconcat([cv2.resize(before[y0:y1, x0:x1], (256, 256)), cv2.resize(after[y0:y1, x0:x1], (256, 256))])
        if not m["inpaint"]:
            cv2.rectangle(pair, (0, 0), (511, 255), (0, 0, 255), 4)           # red frame: flagged, not changed
        tiles.append(pair)
    cv2.imwrite(os.path.join(d, "kit_clean_qa.png"), cv2.vconcat(tiles))
    return rec


def _heights(d, size):
    """Height above the ground and distance from the middle (m, on a 1.82 m man) of every texel; nan where there is none."""
    from . import headfit as HF
    V, _, UV, F = HF._hero(d)
    P = np.round(UV[F] * size - .5).astype(np.int32)
    y, x = V[F][..., 1].mean(1), np.abs(V[F][..., 0]).mean(1)
    Y = np.full((size, size), np.nan, np.float32); X = Y.copy()
    for t, a, b in zip(P, y, x):
        cv2.fillConvexPoly(Y, t, float(a)); cv2.fillConvexPoly(X, t, float(b))
    return Y, X


def blank_kit(d, chin):
    """A generated kit that is not going to be used is painted flat, whole: every texel of cloth and boots, in every map
    and every GLB of d.  Real brands get printed on "blank" kits, and hunting for them one by one misses some.
    `chin`: height of the chin (m, on a 1.82 m man); the head and bare skin are kept.  Walk and run copies are dropped."""
    img = cv2.imread(os.path.join(d, "base_color.png"), cv2.IMREAD_COLOR); size = img.shape[0]
    Y, X = _heights(d, size)
    hsv = cv2.cvtColor(img, cv2.COLOR_BGR2HSV); h, sat = hsv[..., 0], hsv[..., 1]
    skin = ((h < 22) | (h > 174)) & (sat > 70)
    skin &= ~((X < .17) & (Y > .80) & (Y < 1.40)) & ~(Y < .11)                # the trunk and the feet are all cloth
    n, lab, st, _ = cv2.connectedComponentsWithStats(skin.astype(np.uint8), connectivity=8)
    skin &= st[lab, cv2.CC_STAT_AREA] > 1500                                    # a red label is not skin
    body = Y < chin - .035
    cloth = cv2.dilate((body & ~skin).astype(np.uint8), np.ones((9, 9), np.uint8)) > 0
    cloth &= ~(Y >= chin - .035)
    flat = np.zeros_like(img); flat[:] = 235
    flat[(Y > .50) & (Y < 1.00) & (X < .30)] = 128; flat[Y < .11] = 24
    none = np.isnan(Y) & ~(cv2.dilate((~np.isnan(Y) & ~cloth).astype(np.uint8), np.ones((9, 9), np.uint8)) > 0)
    cloth |= none

    def paint(pic, kind):
        s = pic.shape[1]; m = cloth if s == size else cv2.resize(cloth.astype(np.uint8), (s, s), interpolation=cv2.INTER_NEAREST) > 0
        out = pic.copy(); top = 65535 if pic.dtype == np.uint16 else 255
        if kind == "base_color":
            f = flat if s == size else cv2.resize(flat, (s, s), interpolation=cv2.INTER_NEAREST)
            out[m, :3] = f[m] * (top // 255)
        elif kind == "normal":
            out[m, :3] = (top, top // 2 + 1, top // 2 + 1)
        elif kind == "metallic":
            out[m] = 0
        elif kind == "roughness":
            out[m] = int(.8 * top)
        elif kind == "rough":
            out[m, :3] = (0, int(.8 * top), top)
        return out
    for nm in MAPS:
        p = os.path.join(d, nm + ".png")
        if os.path.isfile(p):
            cv2.imwrite(p, paint(cv2.imread(p, cv2.IMREAD_UNCHANGED), nm))
    gone = [g for g in sorted(os.listdir(d)) if g.startswith("anim_") or g.lower().endswith(".fbx") or g in ("kit_clean_qa.png", "review_sheet.png", "preview.png")]
    for g in gone:
        os.remove(os.path.join(d, g))
    done = {g: clean_glb(os.path.join(d, g), None, paint) for g in sorted(os.listdir(d)) if g.endswith(".glb")}
    return {"tool": "sforge/kit_clean.py blank_kit", "why": "the generator printed real sports brands; the kit is not used, so all of it is painted flat",
            "texels_flattened": round(float((cloth & body).mean()), 3), "glb_images": done, "removed": gone}
